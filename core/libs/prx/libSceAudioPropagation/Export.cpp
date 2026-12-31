#include "prx/libSceAudioPropagation/include/Api.hpp"
#include "prx/libSceAudioPropagation/AudioPropagation.hpp"
#include "RenderDsp.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/HostThreadLocal.hpp"

#include <cmath>
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdarg>
#include <cstdint>
#include <condition_variable>
#include <cstring>
#include <cerrno>
#include <mutex>
#include <memory>
#include <optional>
#include <queue>
#include <stdexcept>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace {

using namespace AudioPropagation;

constexpr std::uint32_t RoomAttribute = 0x20000;
constexpr std::uint32_t PortalRoomsAttribute = 0x10001;
constexpr std::uint32_t PortalRowAttribute = 0x10000;
constexpr std::uint32_t PortalOpennessAttribute = 0x10005;

constexpr std::uint64_t SystemMagic = [] {
    constexpr char text[] = "APSYSTEM";
    std::uint64_t value = 0;
    for (int index = 7; index >= 0; --index) value = (value << 8u) | static_cast<unsigned char>(text[index]);
    return value;
}();

struct SystemState {
    std::uint64_t magic;
    void* cpuMemory;
    std::size_t cpuMemorySize;
    std::uint32_t index;
    std::uint32_t frameSamples;
    std::uint32_t maxSources;
    std::uint32_t maxMaterials;
    std::uint32_t pathCapacityPerSource;
    float propagationSpeed;
    std::uint32_t flags;
};

struct SystemLockState {
    explicit SystemLockState(std::uint32_t slot) : index(slot) {}
    std::mutex mutex;
    std::condition_variable changed;
    std::thread::id owner;
    std::size_t depth = 0;
    bool destroying = false;
    std::uint32_t index;
};

enum class Kind { Room, Portal, Source, Material, Path };

struct Object {
    Kind kind;
    AudioPropagationHandle system;
    AudioPropagationHandle parentSource = 0;
    std::uint32_t pathSlot = 0;
};

struct PathState {
    AudioPath data{};
    float gain = 0.0f;
};

struct PcmRecord {
    const void* data;
    std::uint32_t sizeBytes;
    std::uint32_t type;
    std::uint32_t reserved[2];
};

static_assert(sizeof(PcmRecord) == 24);

struct MaterialState {
    std::array<float, 6> absorption{};
    bool uniform = true;
    std::shared_ptr<const Dsp::FilterSpectrum> spectrum;
    std::array<std::uint8_t, 15> opaque{};
    std::array<std::uint8_t, 28> parameters{};
    std::uint32_t index = 0;
};

struct PathResponse {
    bool filtered = false;
    std::array<float, 6> absorption{};
    std::shared_ptr<const Dsp::FilterSpectrum> filterSpectrum;
    float delay = 0.0f;
};

struct PathRender {
    bool active = false;
    const char* unsupported = nullptr;
    PathResponse response{};
    std::optional<PathResponse> pendingResponse;
    std::array<float, 36> ambTarget{};
    std::array<float, 36> ambApplied{};
    std::array<float, 8> panTarget{};
    std::array<float, 8> panApplied{};
    float weightTarget = 0.0f;
    float weightApplied = 0.0f;
    std::array<float, 36> attrOld{};
    std::array<float, 36> attrNew{};
    Dsp::PathFilter pathFilter{};
};

struct SourceRender {
    std::vector<float> pending;
    std::uint32_t pendingType = 0;
    bool hasPending = false;
    std::vector<float> history;
    std::uint64_t written = 0;
};

struct SystemAttributes {
    std::array<float, 3> position{0.0f, 0.0f, 0.0f};
    AudioPropagationHandle room = 0;
    float gateValue = 0.0f;
};

struct SourceState {
    SourceInfo info{};
    SourceRender render{};
    std::vector<AudioPropagationHandle> pathHandles;
    std::vector<PathState> paths;
    std::vector<PathRender> pathRenders;
    std::vector<AudioPropagationHandle> portals;
    bool portalsEnabled = false;
    bool roomRelativeRays = false;
    const void* rayPointer = nullptr;
};

struct PortalAttributes {
    std::array<std::array<float, 4>, 4> rows{{ {1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 0.0f, 1.0f} }};
    std::array<AudioPropagationHandle, 2> rooms{0, 0};
    std::array<float, 3> position{0.0f, 0.0f, 0.0f};
    float openness = 1.0f;
};

struct Registry {
    std::mutex mutex;
    std::unordered_set<AudioPropagationHandle> systems;
    std::vector<AudioPropagationHandle> systemOrder;
    std::array<bool, 64> systemIndices{};
    std::unordered_map<AudioPropagationHandle, std::shared_ptr<SystemLockState>> systemLocks;
    std::unordered_map<AudioPropagationHandle, Object> objects;
    std::unordered_map<AudioPropagationHandle, Object> orphans;
    std::unordered_map<AudioPropagationHandle, SourceState> sources;
    std::unordered_map<AudioPropagationHandle, MaterialState> materials;
    std::unordered_map<AudioPropagationHandle, SystemAttributes> systemAttrs;
    std::unordered_map<AudioPropagationHandle, PortalAttributes> portalAttrs;
    std::unordered_map<AudioPropagationHandle, AudioPropagationHandle> sourceRooms;
    std::unordered_map<AudioPropagationHandle, std::vector<AudioPropagationHandle>> systemSourceSlots;
    std::unordered_map<AudioPropagationHandle, std::vector<AudioPropagationHandle>> systemMaterialSlots;
    std::unordered_map<AudioPropagationHandle, std::vector<AudioPropagationHandle>> systemRoomSlots;
    std::unordered_map<AudioPropagationHandle, std::vector<AudioPropagationHandle>> systemPortalSlots;
    std::mutex reportMutex;
    std::condition_variable reportChanged;
    std::array<std::array<ReportRegistration, 8>, 2> reportHandlers{};
    AudioPropagationHandle next = 1;
};

Registry& registry() {
    static Registry state;
    return state;
}

struct ActiveReportCallbacksTag {};

std::vector<ReportRegistration*>& activeReportCallbacks() {
    return HostThreadLocal<std::vector<ReportRegistration*>, ActiveReportCallbacksTag>();
}

struct RenderScratchTag {};

Dsp::RenderScratch& renderScratch() {
    return HostThreadLocal<Dsp::RenderScratch, RenderScratchTag>();
}

struct ActiveReportCall {
    Registry& state;
    ReportRegistration& registration;

    ActiveReportCall(Registry& currentState, ReportRegistration& currentRegistration)
        : state(currentState), registration(currentRegistration) {
        activeReportCallbacks().push_back(&registration);
    }

    ~ActiveReportCall() {
        activeReportCallbacks().pop_back();
        std::lock_guard lock(state.reportMutex);
        --registration.activeCalls;
        state.reportChanged.notify_all();
    }
};

void require(bool condition, const char* function) {
    if (!condition) throw std::invalid_argument(std::string(function) + ": invalid argument");
}

template <typename T>
bool copyGuestIn(T& dst, const T* src) {
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(&dst, src, sizeof(T));
    errno = savedErrno;
    return copied;
}

template <typename T>
bool copyGuestOut(T* dst, const T& src) {
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(dst, &src, sizeof(T));
    errno = savedErrno;
    return copied;
}

bool copyGuestOutBytes(void* dst, const void* src, std::size_t size) {
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(dst, src, size);
    errno = savedErrno;
    return copied;
}

bool copyGuestInBytes(void* dst, const void* src, std::size_t size) {
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(dst, src, size);
    errno = savedErrno;
    return copied;
}

void requireDescriptor(const AudioPropagationStructDescriptor* desc, std::uint32_t id, std::size_t size, const char* function) {
    require(desc != nullptr, function);
    AudioPropagationStructDescriptor copy{};
    require(copyGuestIn(copy, desc) && copy.id == id && copy.size == size, function);
}

bool validAttributeShape(const Attribute& attribute) {
    switch (attribute.id) {
    case 0:
    case 1:
    case 2:
    case 3:
    case 6:
    case 8:
    case 0x10000:
    case 0x10001:
    case 0x10002:
    case 0x10003:
    case 0x10004:
        return attribute.valueSize == 16;
    case 4:
        return attribute.valueSize == 24;
    case 5:
    case 7:
    case 9:
    case 0x20000:
        return attribute.valueSize == 8;
    case 10:
        return attribute.valueSize == 0x6d0;
    case 11:
    case 12:
        return attribute.valueSize == 32;
    case 0x10005:
        return attribute.valueSize == 1;
    case 0x20001:
        return attribute.valueSize == 4;
    default:
        return false;
    }
}

template <typename Callback>
std::int32_t withValidatedAttributes(const Attribute* attributes, std::uint32_t count, const char* function, Callback&& onAllValidated) {
    if (attributes == nullptr) return ErrorNullPointer;
    if (count == 0) return ErrorInvalidArgument;
    constexpr std::uint32_t kStackCap = 64;
    std::array<Attribute, kStackCap> stackAttrs{};
    std::vector<Attribute> heapAttrs;
    const Attribute* validated = nullptr;
    if (count <= kStackCap) {
        const int savedErrno = errno;
        const bool read = GuestCopyIn_nid_no_patch(stackAttrs.data(), attributes, static_cast<std::size_t>(count) * sizeof(Attribute));
        errno = savedErrno;
        require(read, function);
        validated = stackAttrs.data();
    } else {
        constexpr std::uint32_t Chunk = 2048;
        for (std::uint32_t done = 0; done < count;) {
            const std::uint32_t step = std::min(Chunk, count - done);
            heapAttrs.resize(done + step);
            const int savedErrno = errno;
            const bool read = GuestCopyIn_nid_no_patch(heapAttrs.data() + done, attributes + done, step * sizeof(Attribute));
            errno = savedErrno;
            require(read, function);
            done += step;
        }
        validated = heapAttrs.data();
    }
    for (std::uint32_t index = 0; index < count; ++index) {
        if (validated[index].value == nullptr) return ErrorNullPointer;
        if (!validAttributeShape(validated[index])) return ErrorInvalidArgument;
    }
    onAllValidated(validated, count);
    return 0;
}

bool readSystemState(AudioPropagationHandle system, SystemState& configuration) {
    return copyGuestIn(configuration, reinterpret_cast<const SystemState*>(system));
}

bool liveSystem(Registry& state, AudioPropagationHandle system) {
    if (!state.systems.contains(system)) return false;
    std::uint64_t magic = 0;
    return copyGuestIn(magic, reinterpret_cast<const std::uint64_t*>(system)) && magic == SystemMagic;
}

void requireSystem(Registry& state, AudioPropagationHandle system, const char* function) {
    require(liveSystem(state, system), function);
}

const Object& requireObject(Registry& state, AudioPropagationHandle handle, Kind kind, const char* function) {
    const auto found = state.objects.find(handle);
    require(found != state.objects.end() && found->second.kind == kind && liveSystem(state, found->second.system), function);
    return found->second;
}

bool isRoomInSystem(const Registry& state, AudioPropagationHandle room, AudioPropagationHandle system) {
    const auto found = state.objects.find(room);
    return found != state.objects.end() && found->second.kind == Kind::Room && found->second.system == system;
}

bool isLiveMaterialInSystem(const Registry& state, AudioPropagationHandle handle, AudioPropagationHandle system) {
    if (handle == 0) return true;
    const auto found = state.objects.find(handle);
    return found != state.objects.end() && found->second.kind == Kind::Material && found->second.system == system && liveSystem(const_cast<Registry&>(state), system);
}

struct PortalListValue {
    const AudioPropagationHandle* handles;
    std::uint32_t count;
    std::uint8_t enabled;
    std::uint8_t reserved[3];
};

static_assert(sizeof(PortalListValue) == 16);

void validateId8Attribute(Registry& state, AudioPropagationHandle system, const Attribute& attribute, std::int32_t& result, std::vector<AudioPropagationHandle>* stored) {
    PortalListValue value{};
    if (!copyGuestIn(value, static_cast<const PortalListValue*>(attribute.value))) {
        result = ErrorNullPointer;
        return;
    }
    if (value.enabled == 0) {
        if (stored) stored->clear();
        return;
    }
    if (!value.handles) {
        result = ErrorNullPointer;
        return;
    }
    if (value.count == 0 || value.count > 32) {
        result = ErrorInvalidArgument;
        return;
    }
    std::vector<AudioPropagationHandle> handles(value.count);
    if (!copyGuestInBytes(handles.data(), value.handles, static_cast<std::size_t>(value.count) * sizeof(AudioPropagationHandle))) {
        result = ErrorNullPointer;
        return;
    }
    for (const auto handle : handles) {
        const auto found = state.objects.find(handle);
        if (found == state.objects.end() || found->second.kind != Kind::Portal || found->second.system != system || !liveSystem(state, system)) {
            result = ErrorInvalidHandle;
            return;
        }
    }
    if (stored) *stored = std::move(handles);
}

void validateId10Attribute(Registry& state, AudioPropagationHandle system, const Attribute& attribute, std::int32_t& result) {
    std::array<std::uint8_t, 0x6d0> raw{};
    if (!copyGuestInBytes(raw.data(), attribute.value, raw.size())) {
        result = ErrorNullPointer;
        return;
    }
    for (std::size_t index = 0; index < 36; ++index) {
        const std::size_t base = 0x10 + index * 0x30;
        float values[4]{};
        std::memcpy(&values[0], raw.data() + base + 0x00, sizeof(float));
        std::memcpy(&values[1], raw.data() + base + 0x04, sizeof(float));
        std::memcpy(&values[2], raw.data() + base + 0x08, sizeof(float));
        std::memcpy(&values[3], raw.data() + base + 0x10, sizeof(float));
        if (!std::isfinite(values[0]) || !std::isfinite(values[1]) || !std::isfinite(values[2]) || !std::isfinite(values[3]) || values[3] < 0.0f) {
            result = ErrorInvalidArgument;
            return;
        }
        std::uint32_t kind = 0;
        std::memcpy(&kind, raw.data() + base + 0x18, sizeof(kind));
        if (kind > 0x0f || (kind & 3u) == 3u || (kind >= 8u && (kind & 4u) != 0)) {
            result = ErrorInvalidArgument;
            return;
        }
        for (const std::size_t offset : {std::size_t{0x20}, std::size_t{0x28}}) {
            AudioPropagationHandle material = 0;
            std::memcpy(&material, raw.data() + base + offset, sizeof(material));
            if (!isLiveMaterialInSystem(state, material, system)) {
                result = ErrorInvalidArgument;
                return;
            }
        }
    }
}

void validateId11Attribute(const Attribute& attribute, std::int32_t& result, std::uint32_t pathCapacity) {
    struct Value {
        std::uint8_t reserved[0x10];
        const void* entries;
        std::uint32_t count;
        std::uint32_t reserved1;
    };
    struct Entry {
        const float* values;
        std::uint32_t count;
        std::uint32_t reserved;
    };
    static_assert(sizeof(Value) == 32);
    static_assert(sizeof(Entry) == 16);
    Value value{};
    if (!copyGuestIn(value, static_cast<const Value*>(attribute.value))) {
        result = ErrorNullPointer;
        return;
    }
    if (!value.entries) {
        result = ErrorNullPointer;
        return;
    }
    if (value.count != pathCapacity) {
        result = ErrorInvalidArgument;
        return;
    }
    const auto* entries = static_cast<const Entry*>(value.entries);
    for (std::uint32_t index = 0; index < pathCapacity; ++index) {
        Entry entry{};
        if (!copyGuestIn(entry, entries + index)) {
            result = ErrorNullPointer;
            return;
        }
        if (entry.count == 0 || entry.count > 36) {
            result = ErrorInvalidArgument;
            return;
        }
        if (!entry.values) {
            result = ErrorNullPointer;
            return;
        }
        std::array<float, 36> values{};
        if (!copyGuestInBytes(values.data(), entry.values, static_cast<std::size_t>(entry.count) * sizeof(float))) {
            result = ErrorNullPointer;
            return;
        }
        for (std::uint32_t element = 0; element < entry.count; ++element) {
            if (!std::isfinite(values[element])) {
                result = ErrorInvalidArgument;
                return;
            }
        }
    }
}

void validateId12Attribute(const Attribute& attribute, std::int32_t& result, std::uint32_t pathCapacity) {
    struct Value {
        std::uint8_t reserved[0x10];
        const void* entries;
        std::uint32_t count;
        std::uint32_t reserved1;
    };
    struct Entry {
        const void* elements;
        std::uint32_t count;
        std::uint32_t reserved;
    };
    struct Element {
        float values[6];
        std::uint32_t type;
    };
    static_assert(sizeof(Value) == 32);
    static_assert(sizeof(Entry) == 16);
    static_assert(sizeof(Element) == 0x1c);
    Value value{};
    if (!copyGuestIn(value, static_cast<const Value*>(attribute.value))) {
        result = ErrorNullPointer;
        return;
    }
    if (value.count == 0 || value.count > pathCapacity) {
        result = ErrorInvalidArgument;
        return;
    }
    if (!value.entries) {
        result = ErrorNullPointer;
        return;
    }
    const auto* entries = static_cast<const Entry*>(value.entries);
    for (std::uint32_t index = 0; index < value.count; ++index) {
        Entry entry{};
        if (!copyGuestIn(entry, entries + index)) {
            result = ErrorNullPointer;
            return;
        }
        if (entry.count == 0 || entry.count > 3) {
            result = ErrorInvalidArgument;
            return;
        }
        if (!entry.elements) {
            result = ErrorNullPointer;
            return;
        }
        const auto* elements = static_cast<const Element*>(entry.elements);
        for (std::uint32_t element = 0; element < entry.count; ++element) {
            Element data{};
            if (!copyGuestIn(data, elements + element)) {
                result = ErrorNullPointer;
                return;
            }
            if (data.type > 3) {
                result = ErrorInvalidArgument;
                return;
            }
            for (const float number : data.values) {
                if (!std::isfinite(number)) {
                    result = ErrorInvalidArgument;
                    return;
                }
            }
            if (data.values[3] == 0.0f) {
                result = ErrorInvalidArgument;
                return;
            }
        }
    }
}

struct AttributeVectorValue {
    std::uint8_t reserved[0x10];
    const void* entries;
    std::uint32_t count;
    std::uint32_t reserved1;
};
struct AttributeFloatEntry {
    const float* values;
    std::uint32_t count;
    std::uint32_t reserved;
};
struct AttributeElementEntry {
    const void* elements;
    std::uint32_t count;
    std::uint32_t reserved;
};
struct AttributeElement {
    float values[6];
    std::uint32_t type;
};
static_assert(sizeof(AttributeVectorValue) == 32);
static_assert(sizeof(AttributeFloatEntry) == 16);
static_assert(sizeof(AttributeElementEntry) == 16);
static_assert(sizeof(AttributeElement) == 0x1c);

void applyId11Attribute(SourceState& sourceState, const Attribute& attribute, std::int32_t& result) {
    AttributeVectorValue value{};
    if (!copyGuestIn(value, static_cast<const AttributeVectorValue*>(attribute.value))) {
        result = ErrorNullPointer;
        return;
    }
    const auto* entries = static_cast<const AttributeFloatEntry*>(value.entries);
    for (std::uint32_t index = 0; index < value.count && index < sourceState.pathRenders.size(); ++index) {
        AttributeFloatEntry entry{};
        if (!copyGuestIn(entry, entries + index)) {
            result = ErrorNullPointer;
            return;
        }
        if (entry.count == 0 || entry.count > 36) {
            result = ErrorInvalidArgument;
            return;
        }
        std::array<float, 36> values{};
        if (!copyGuestInBytes(values.data(), entry.values, static_cast<std::size_t>(entry.count) * sizeof(float))) {
            result = ErrorNullPointer;
            return;
        }
        sourceState.pathRenders[index].attrNew = values;
    }
}

void applyId12Attribute(SourceState& sourceState, const Attribute& attribute, std::int32_t& result) {
    AttributeVectorValue value{};
    if (!copyGuestIn(value, static_cast<const AttributeVectorValue*>(attribute.value))) {
        result = ErrorNullPointer;
        return;
    }
    const auto* entries = static_cast<const AttributeElementEntry*>(value.entries);
    for (std::uint32_t index = 0; index < value.count && index < sourceState.pathRenders.size(); ++index) {
        AttributeElementEntry entry{};
        if (!copyGuestIn(entry, entries + index)) {
            result = ErrorNullPointer;
            return;
        }
        if (entry.count == 0 || entry.count > 3) {
            result = ErrorInvalidArgument;
            return;
        }
        const auto* elements = static_cast<const AttributeElement*>(entry.elements);
        auto& filter = sourceState.pathRenders[index].pathFilter;
        for (std::uint32_t elementIndex = 0; elementIndex < entry.count && elementIndex < filter.stages.size(); ++elementIndex) {
            AttributeElement data{};
            if (!copyGuestIn(data, elements + elementIndex)) {
                result = ErrorNullPointer;
                return;
            }
            auto& stage = filter.stages[elementIndex];
            if ((data.values[3]) == 0.0f) {
                result = ErrorInvalidArgument;
                return;
            }
            if ((data.type & 2u) != 0) {
                stage.y1 = 0.0f;
                stage.y2 = 0.0f;
                stage.x1 = 0.0f;
                stage.x2 = 0.0f;
            }
            if ((data.type & 1u) != 0) {
                const float denominator = data.values[3];
                stage.a0 = data.values[0] / denominator;
                stage.a1 = data.values[1] / denominator;
                stage.a2 = data.values[2] / denominator;
                stage.b1 = data.values[4] / denominator;
                stage.b2 = data.values[5] / denominator;
            }
        }
    }
}

AudioPropagationHandle createObjectLocked(Registry& state, AudioPropagationHandle system, Kind kind, AudioPropagationHandle* out, const char* function, AudioPropagationHandle parentSource = 0, std::uint32_t pathSlot = 0) {
    require(out != nullptr, function);
    requireSystem(state, system, function);
    const auto handle = state.next++;
    if (!copyGuestOut(out, handle)) return 0;
    state.objects.emplace(handle, Object{kind, system, parentSource, pathSlot});
    return handle;
}

std::int32_t destroyObject(AudioPropagationHandle system, AudioPropagationHandle handle, Kind kind) {
    auto& state = registry();
    std::lock_guard lock(state.mutex);
    const auto orphan = state.orphans.find(handle);
    if (orphan != state.orphans.end() && orphan->second.kind == kind && orphan->second.system == system) {
        if (kind == Kind::Room) {
            const auto slotsIt = state.systemRoomSlots.find(system);
            if (slotsIt != state.systemRoomSlots.end()) {
                for (auto& slot : slotsIt->second) {
                    if (slot == handle) slot = 0;
                }
            }
        }
        if (kind == Kind::Portal) {
            const auto slotsIt = state.systemPortalSlots.find(system);
            if (slotsIt != state.systemPortalSlots.end()) {
                for (auto& slot : slotsIt->second) {
                    if (slot == handle) slot = 0;
                }
            }
        }
        state.orphans.erase(orphan);
        return 0;
    }
    const auto found = state.objects.find(handle);
    if (found == state.objects.end() || found->second.kind != kind || found->second.system != system || !liveSystem(state, found->second.system)) return ErrorInvalidHandle;
    if (kind == Kind::Source) {
        const auto sourceIt = state.sources.find(handle);
        if (sourceIt != state.sources.end()) {
            for (const auto path : sourceIt->second.pathHandles) {
                state.objects.erase(path);
            }
            state.sources.erase(sourceIt);
        }
        const auto slotsIt = state.systemSourceSlots.find(system);
        if (slotsIt != state.systemSourceSlots.end()) {
            for (auto& slot : slotsIt->second) {
                if (slot == handle) slot = 0;
            }
        }
        state.sourceRooms.erase(handle);
    }
    if (kind == Kind::Portal) {
        state.portalAttrs.erase(handle);
        const auto slotsIt = state.systemPortalSlots.find(system);
        if (slotsIt != state.systemPortalSlots.end()) {
            for (auto& slot : slotsIt->second) {
                if (slot == handle) slot = 0;
            }
        }
    }
    if (kind == Kind::Room) {
        const auto slotsIt = state.systemRoomSlots.find(system);
        if (slotsIt != state.systemRoomSlots.end()) {
            for (auto& slot : slotsIt->second) {
                if (slot == handle) slot = 0;
            }
        }
    }
    state.objects.erase(handle);
    return 0;
}

std::int32_t checkedRayCount(std::uint32_t* count, std::uint32_t expected, const char* function) {
    (void)function;
    if (count == nullptr) return ErrorNullPointer;
    std::uint32_t capacity = 0;
    if (!copyGuestIn(capacity, count)) return ErrorNullPointer;
    if (capacity != expected) return ErrorInvalidArgument;
    if (!copyGuestOut(count, capacity)) return ErrorNullPointer;
    return 0;
}

std::int32_t validateRays(const void* rays, std::uint32_t count) {
    for (std::uint32_t index = 0; index < count; ++index) {
        Ray ray{};
        const auto* at = reinterpret_cast<const Ray*>(static_cast<const std::byte*>(rays) + static_cast<std::size_t>(index) * RaySize);
        if (!copyGuestIn(ray, at)) return ErrorNullPointer;
        if (ray.desc.id != RayId || ray.desc.size != RaySize) return ErrorInvalidDescriptor;
    }
    return 0;
}

std::int32_t writeRayFields(void* ray, const std::array<float, 3>& origin, const std::array<float, 3>& direction) {
    auto* base = static_cast<std::byte*>(ray);
    const std::array<float, 3> zero3{};
    const std::uint64_t zero2 = 0;
    if (!copyGuestOut(reinterpret_cast<std::array<float, 3>*>(base + 0x10), origin)) return ErrorNullPointer;
    if (!copyGuestOut(reinterpret_cast<std::array<float, 3>*>(base + 0x20), direction)) return ErrorNullPointer;
    if (!copyGuestOut(reinterpret_cast<std::array<float, 3>*>(base + 0x30), zero3)) return ErrorNullPointer;
    if (!copyGuestOut(reinterpret_cast<std::array<float, 3>*>(base + 0x40), zero3)) return ErrorNullPointer;
    if (!copyGuestOut(reinterpret_cast<std::uint64_t*>(base + 0x50), zero2)) return ErrorNullPointer;
    return 0;
}

void requireNoPropagation(bool none, const char* function) {
    if (!none) throw std::runtime_error(std::string(function) + ": rays or audio paths are outside the no-propagation model");
}

SourceInfo DefaultSourceInfo(AudioPropagationHandle system, std::uint32_t pathCapacity) {
    SourceInfo info{};
    info.system = system;
    info.direction[2] = 1.0f;
    info.attribute2Mode = 3;
    info.attribute2Values[0] = 100.0f;
    info.attribute2Values[1] = 1.0f;
    info.attribute2Values[2] = 1.0f;
    info.attribute3Values[0] = 1.0f;
    info.attribute3Values[1] = 30.0f;
    info.attribute3Values[2] = 0.7f;
    info.attribute3Values[3] = 270.0f;
    info.pathCapacity = pathCapacity;
    info.parameter76 = 1;
    return info;
}

bool StoreSourceAttribute(SourceInfo& info, const Attribute& attribute) {
    if (attribute.id > 3) return true;
    std::array<float, 4> values{};
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(values.data(), attribute.value, sizeof(values));
    errno = savedErrno;
    if (!copied) return false;
    switch (attribute.id) {
        case 0:
            std::memcpy(info.position, values.data(), sizeof(info.position));
            std::memcpy(&info.reserved20, values.data() + 3, sizeof(info.reserved20));
            break;
        case 1: {
            float length = std::sqrt(values[0] * values[0] + values[1] * values[1] + values[2] * values[2]);
            if (length < 1.1920928955078125e-07f) length = 1.0f;
            info.direction[0] = values[0] / length;
            info.direction[1] = values[1] / length;
            info.direction[2] = values[2] / length;
            break;
        }
        case 2:
            std::memcpy(&info.attribute2Mode, values.data(), sizeof(info.attribute2Mode));
            std::memcpy(info.attribute2Values, values.data() + 1, sizeof(info.attribute2Values));
            break;
        case 3: std::memcpy(info.attribute3Values, values.data(), sizeof(info.attribute3Values)); break;
        default: break;
    }
    return true;
}

std::int32_t validatePathGain(float gain) {
    if (!std::isfinite(gain) || gain < 0.0f || gain > 1.0f) return ErrorInvalidArgument;
    return 0;
}

std::int32_t validatePathEnvelope(const AudioPath& data) {
    if (data.desc.id != PathId || data.desc.size != sizeof(AudioPath)) return ErrorInvalidDescriptor;
    for (std::uint32_t index = 0; index < data.pointCount && index < MaxPathPoints; ++index) {
        const auto& point = data.points[index];
        if (!std::isfinite(point.position[0]) || !std::isfinite(point.position[1]) || !std::isfinite(point.position[2])) return ErrorInvalidArgument;
    }
    return 0;
}

std::int32_t validatePathBody(const Registry& state, AudioPropagationHandle system, const AudioPath& data) {
    if (data.pointCount != 3) return ErrorInvalidArgument;
    for (std::uint32_t index = 0; index < data.pointCount; ++index) {
        const auto& point = data.points[index];
        if (point.desc.id != PathPointId || point.desc.size != sizeof(PathPoint)) return ErrorInvalidDescriptor;
        if (point.material != 0) {
            const auto found = state.objects.find(point.material);
            if (found == state.objects.end() || found->second.kind != Kind::Material || found->second.system != system || !liveSystem(const_cast<Registry&>(state), system)) return ErrorInvalidArgument;
        }
    }
    return 0;
}

constexpr std::size_t MaterialBandTaps = Dsp::MaterialBandTaps;
constexpr std::size_t HistorySize = Dsp::HistorySize;

float distanceGain(const SourceInfo& info, float d) {
    const float maxDistance = info.attribute2Values[0];
    const float factor = info.attribute2Values[1];
    const float reference = info.attribute2Values[2];
    const auto mode = info.attribute2Mode;
    if (mode >= 3) d = std::clamp(d, reference, std::max(reference, maxDistance));
    switch (mode % 3) {
    case 0: {
        const float denominator = reference + factor * (d - reference);
        return denominator > 0.0f ? reference / denominator : 1.0f;
    }
    case 1: {
        const float span = maxDistance - reference;
        if (span <= 0.0f) return 1.0f;
        return std::max(0.0f, 1.0f - factor * (d - reference) / span);
    }
    default:
        if (reference <= 0.0f || d <= 0.0f) return 1.0f;
        return std::pow(d / reference, -factor);
    }
}

float coneGain(const SourceInfo& info, const float* toward) {
    const float* direction = info.direction;
    const float lengthA = std::sqrt(direction[0] * direction[0] + direction[1] * direction[1] + direction[2] * direction[2]);
    const float lengthB = std::sqrt(toward[0] * toward[0] + toward[1] * toward[1] + toward[2] * toward[2]);
    if (lengthA <= 0.0f || lengthB <= 0.0f) return info.attribute3Values[0];
    const float cosine = std::clamp((direction[0] * toward[0] + direction[1] * toward[1] + direction[2] * toward[2]) / (lengthA * lengthB), -1.0f, 1.0f);
    const float angle = std::acos(cosine) * 180.0f / 3.14159265358979f;
    const float inner = info.attribute3Values[1] * 0.5f;
    const float outer = info.attribute3Values[3] * 0.5f;
    if (angle <= inner) return info.attribute3Values[0];
    if (angle >= outer || outer <= inner) return info.attribute3Values[2];
    const float t = (angle - inner) / (outer - inner);
    return info.attribute3Values[0] + t * (info.attribute3Values[2] - info.attribute3Values[0]);
}

PathRender buildPathRender(const Registry& state, const SourceState& sourceState, std::uint32_t slot, const SystemState& system, const PathState& updated) {
    PathRender render = sourceState.pathRenders[slot];
    const auto& data = updated.data;
    render.pendingResponse.reset();
    render.active = false;
    render.unsupported = nullptr;
    render.ambTarget.fill(0.0f);
    render.panTarget.fill(0.0f);
    render.weightTarget = 0.0f;
    if (updated.gain <= 0.0f || data.pointCount == 0 || (data.flags & PathInvalid) != 0) {
        return render;
    }
    render.active = true;
    if ((data.flags & PathPortal) != 0) {
        render.unsupported = "a portal path";
        return render;
    }
    if (data.pointCount != 3) {
        render.unsupported = "a path without exactly three points";
        return render;
    }
    if (data.points[0].material != 0 || data.points[2].material != 0 || data.points[1].material == 0) {
        render.unsupported = "a path whose middle point has no material or whose end points have one";
        return render;
    }
    const auto& info = sourceState.info;
    if (info.attribute2Mode > 5) {
        render.unsupported = "a rolloff model above 5";
        return render;
    }
    float length = 0.0f;
    float gain = updated.gain;
    for (std::uint32_t index = 0; index < data.pointCount; ++index) {
        const auto& point = data.points[index];
        gain *= point.gain;
        if (index + 1 < data.pointCount) {
            const auto& next = data.points[index + 1];
            const float dx = next.position[0] - point.position[0];
            const float dy = next.position[1] - point.position[1];
            const float dz = next.position[2] - point.position[2];
            length += std::sqrt(dx * dx + dy * dy + dz * dz);
        }
    }
    const auto& material = state.materials.at(data.points[1].material);
    const auto& absorption = material.absorption;
    auto& response = render.pendingResponse.emplace();
    response.absorption = absorption;
    if (material.uniform) {
        gain *= 1.0f - absorption[0];
    } else {
        response.filtered = true;
        response.filterSpectrum = material.spectrum;
    }
    const float sourceDistance = std::sqrt(info.position[0] * info.position[0] + info.position[1] * info.position[1] + info.position[2] * info.position[2]);
    if (!std::isfinite(sourceDistance) || !std::isfinite(length)) throw std::runtime_error(std::string(__func__) + ": a source position or path length that is not finite is not measured");
    const float speed = system.propagationSpeed;
    response.delay = std::max(0.0f, length - sourceDistance) * 48000.0f / speed + 256.0f + (sourceDistance > 0.0f ? static_cast<float>(system.frameSamples) : 0.0f);
    const auto maximumDelay = static_cast<float>(HistorySize - system.frameSamples - MaterialBandTaps);
    if (!std::isfinite(response.delay) || response.delay > maximumDelay) throw std::runtime_error(std::string(__func__) + ": a path delay above " + std::to_string(static_cast<std::uint64_t>(maximumDelay)) + " samples is not supported");
    const float toward[3] = {data.points[1].position[0] - info.position[0], data.points[1].position[1] - info.position[1], data.points[1].position[2] - info.position[2]};
    gain *= distanceGain(info, length) * coneGain(info, toward);
    const auto& arrival = data.points[1].position;
    const auto& listener = data.points[2].position;
    float v[3] = {arrival[0] - listener[0], arrival[1] - listener[1], arrival[2] - listener[2]};
    const float norm = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (norm > 0.0f) {
        for (auto& component : v) component /= norm;
    }
    render.weightTarget = gain;
    Dsp::ambisonicCoefficients(v, render.ambTarget.data());
    for (auto& coefficient : render.ambTarget) coefficient *= gain;
    Dsp::panCoefficients(v, render.panTarget.data());
    for (auto& coefficient : render.panTarget) coefficient *= gain;
    return render;
}

struct PreparedPathUpdate {
    std::uint32_t slot = 0;
    PathState state{};
    PathRender render{};
};

void commitPathUpdate(SourceState& sourceState, const PreparedPathUpdate& update) {
    sourceState.paths[update.slot] = update.state;
    sourceState.pathRenders[update.slot] = update.render;
}

}

extern "C" {

std::int32_t APS5_VABI sceAudioPropagationSystemQueryMemory(const SystemOptions* options, AudioPropagationSystemMemory* outMemory) {
    if (!options || !outMemory) return ErrorNullPointer;
    AudioPropagationSystemMemory localMemory{};
    if (!copyGuestIn(localMemory, outMemory)) return ErrorNullPointer;
    if (localMemory.desc.id != SystemMemoryId || localMemory.desc.size != SystemMemorySize) return static_cast<std::int32_t>(0x8A700007);
    SystemOptions localOptions{};
    if (!copyGuestIn(localOptions, options)) return ErrorNullPointer;
    localMemory.p_cpu_mem = nullptr;
    localMemory.size_cpu_mem = 0;
    localMemory.p_gpu_mem = nullptr;
    localMemory.size_gpu_mem = 0;
    if (!copyGuestOut(outMemory, localMemory)) return ErrorNullPointer;
    if (localOptions.desc.id != SystemOptionsId || localOptions.desc.size != SystemOptionsSize) return static_cast<std::int32_t>(0x8A700007);
    if (localOptions.maxSources == 0 || localOptions.maxSources > 64 || localOptions.maxMaterials == 0 || localOptions.maxMaterials > 64 || localOptions.parameter24 != 6 || localOptions.reflectionOrder == 0 || localOptions.reflectionOrder > 2) return ErrorInvalidArgument;
    const auto frameSamples = localOptions.frameSamples;
    if (frameSamples != 256 && frameSamples != 512 && frameSamples != 1024 && frameSamples != 2048 && frameSamples != 4096) return ErrorInvalidArgument;
    if (!(localOptions.propagationSpeed > 0x1p-23f) || localOptions.propagationSpeed > 1372.0f || !(localOptions.maxPathLength > 0x1p-23f) || localOptions.maxPathLength > 1372.0f || localOptions.flags > 31 || ((localOptions.flags & 1) && frameSamples != 512)) return ErrorInvalidArgument;
    const std::uint64_t sources = localOptions.maxSources;
    const std::uint64_t paths = sources * (localOptions.reflectionOrder == 1 ? 6 : 36);
    const float delaySeconds = localOptions.maxPathLength / localOptions.propagationSpeed;
    const float delaySamples = delaySeconds * 48000.0f;
    const auto delayCapacity = static_cast<std::uint64_t>(std::ceil(delaySamples));
    std::uint64_t bytes = sources * 1024 + paths * (32 * (localOptions.reflectionOrder + 2) + 8928);
    bytes += frameSamples == 256 ? 2048 : 4 * frameSamples;
    bytes += 4 * delayCapacity * sources;
    bytes += bytes & 15;
    bytes += 160 * paths + 12352 + 4208 * localOptions.maxMaterials;
    if (frameSamples == 256) bytes += sources * ((localOptions.flags & 2) ? 36896 : 16416);
    if (localOptions.flags & 4) bytes += 2000656;
    if (localOptions.flags & 8) bytes += 288 * paths;
    if (localOptions.flags & 16) bytes += 144 * paths;
    std::uint64_t gpuBytes = 0;
    if ((localOptions.flags & 0x21u) != 0) {
        const std::uint64_t base = sources * 0x90000ull + 0x4000ull;
        std::uint64_t detailed = 0;
        if ((localOptions.flags & 0x20u) != 0) {
            const float delaySamples = std::ceil((localOptions.maxPathLength / localOptions.propagationSpeed) * 48000.0f);
            const std::uint64_t delay = static_cast<std::uint32_t>(static_cast<std::int64_t>(delaySamples));
            detailed = ((delay * 4 + 0x1ee7full) & ~0x3ffull) * sources;
        } else {
            const std::uint64_t pathsPerSource = localOptions.reflectionOrder == 1 ? 6 : (localOptions.reflectionOrder == 2 ? 36 : 0);
            detailed = sources * pathsPerSource * 0x25300ull;
        }
        detailed = (detailed & ~0x3fffull) + 0x4000ull;
        gpuBytes = std::max(base, detailed);
    }
    localMemory.p_cpu_mem = nullptr;
    localMemory.size_cpu_mem = bytes + 5368 - ((bytes & 15) ^ 8);
    localMemory.p_gpu_mem = nullptr;
    localMemory.size_gpu_mem = gpuBytes;
    if (!copyGuestOut(outMemory, localMemory)) return ErrorNullPointer;
    return 0;
}

std::int32_t APS5_VABI sceAudioPropagationSystemCreate(const SystemOptions* options, const AudioPropagationSystemMemory* memory, AudioPropagationHandle* outSystem) {
    if (!options || !memory || !outSystem) return ErrorNullPointer;
    SystemOptions localOptions{};
    if (!copyGuestIn(localOptions, options)) return ErrorNullPointer;
    AudioPropagationSystemMemory localMemory{};
    if (!copyGuestIn(localMemory, memory)) return ErrorNullPointer;
    if (!localMemory.p_cpu_mem) return ErrorNullPointer;
    if (localMemory.desc.id != SystemMemoryId || localMemory.desc.size != SystemMemorySize) return ErrorInvalidDescriptor;
    if (localMemory.size_cpu_mem == 0) return ErrorInvalidArgument;
    if ((localOptions.flags & 0x21u) != 0) {
        if (localMemory.size_gpu_mem == 0) return ErrorInvalidArgument;
        if ((localOptions.flags & 0x20u) != 0 && (reinterpret_cast<std::uintptr_t>(localMemory.p_gpu_mem) & 0x7fu) != 0) return ErrorNullPointer;
    }
    auto requiredMemory = localMemory;
    const auto result = sceAudioPropagationSystemQueryMemory(&localOptions, &requiredMemory);
    if (result != 0) return result;
    const auto address = reinterpret_cast<std::uintptr_t>(localMemory.p_cpu_mem);
    require(address % alignof(SystemState) == 0, __func__);
    if (localMemory.size_cpu_mem < requiredMemory.size_cpu_mem) return ErrorInsufficientMemory;
    if (localMemory.size_gpu_mem < requiredMemory.size_gpu_mem) return ErrorInsufficientMemory;
    if (localMemory.size_gpu_mem != 0 && !localMemory.p_gpu_mem) return ErrorNullPointer;
    if ((localOptions.flags & 1u) != 0 && localMemory.size_gpu_mem != 0) NotImplemented_nid_no_patch(__func__);
    auto& state = registry();
    std::lock_guard lock(state.mutex);
    require(!state.systems.contains(address), __func__);
    const auto freeIndex = std::find(state.systemIndices.begin(), state.systemIndices.end(), false);
    if (freeIndex == state.systemIndices.end()) return ErrorLimitReached;
    const auto index = static_cast<std::uint32_t>(freeIndex - state.systemIndices.begin());
    if (!copyGuestOut(outSystem, static_cast<AudioPropagationHandle>(address))) return ErrorNullPointer;
    if (!copyGuestOut(static_cast<SystemState*>(localMemory.p_cpu_mem), SystemState{
        SystemMagic,
        localMemory.p_cpu_mem,
        localMemory.size_cpu_mem,
        index,
        localOptions.frameSamples,
        localOptions.maxSources,
        localOptions.maxMaterials,
        localOptions.reflectionOrder == 1 ? 6u : 36u,
        localOptions.propagationSpeed,
        localOptions.flags,
    })) return ErrorNullPointer;
    state.systems.insert(address);
    state.systemOrder.push_back(address);
    state.systemIndices[index] = true;
    state.systemLocks.emplace(address, std::make_shared<SystemLockState>(index));
    state.systemSourceSlots[address] = std::vector<AudioPropagationHandle>(localOptions.maxSources, 0);
    state.systemMaterialSlots[address] = std::vector<AudioPropagationHandle>(localOptions.maxMaterials, 0);
    state.systemRoomSlots[address] = std::vector<AudioPropagationHandle>(32, 0);
    state.systemPortalSlots[address] = std::vector<AudioPropagationHandle>(32, 0);
    return 0;
}

std::int32_t APS5_VABI sceAudioPropagationSystemDestroy(AudioPropagationHandle system) {
    auto& state = registry();
    std::shared_ptr<SystemLockState> systemLock;
    {
        std::lock_guard lock(state.mutex);
        if (!liveSystem(state, system)) return ErrorInvalidHandle;
        const auto foundLock = state.systemLocks.find(system);
        if (foundLock == state.systemLocks.end()) return ErrorInvalidHandle;
        systemLock = foundLock->second;
    }
    {
        std::unique_lock systemGuard(systemLock->mutex);
        if (systemLock->destroying) return ErrorInvalidHandle;
        if (systemLock->owner == std::this_thread::get_id()) return ErrorInvalidArgument;
        systemLock->destroying = true;
        systemLock->changed.notify_all();
        systemLock->changed.wait(systemGuard, [&] { return systemLock->depth == 0; });
    }
    std::lock_guard lock(state.mutex);
    const auto lockFound = state.systemLocks.find(system);
    if (lockFound == state.systemLocks.end() || lockFound->second != systemLock) return ErrorInvalidHandle;
    if (!liveSystem(state, system)) {
        std::lock_guard systemGuard(systemLock->mutex);
        systemLock->destroying = false;
        systemLock->changed.notify_all();
        return ErrorInvalidHandle;
    }
    const std::uint64_t clearedMagic = 0;
    if (!copyGuestOutBytes(reinterpret_cast<void*>(system), &clearedMagic, sizeof(clearedMagic))) {
        std::lock_guard systemGuard(systemLock->mutex);
        systemLock->destroying = false;
        systemLock->changed.notify_all();
        return ErrorNullPointer;
    }
    std::erase_if(state.sources, [&](const auto& entry) { return entry.second.info.system == system; });
    std::erase_if(state.materials, [&](const auto& entry) { return state.objects.at(entry.first).system == system; });
    std::erase_if(state.objects, [&](const auto& entry) {
        if (entry.second.system != system) return false;
        if (entry.second.kind != Kind::Path) state.orphans.insert(entry);
        if (entry.second.kind == Kind::Source) state.sourceRooms.erase(entry.first);
        if (entry.second.kind == Kind::Portal) state.portalAttrs.erase(entry.first);
        return true;
    });
    state.systemIndices[systemLock->index] = false;
    std::erase(state.systemOrder, system);
    state.systemLocks.erase(system);
    state.systemAttrs.erase(system);
    state.systemSourceSlots.erase(system);
    state.systemMaterialSlots.erase(system);
    state.systemRoomSlots.erase(system);
    state.systemPortalSlots.erase(system);
    state.systems.erase(system);
    return 0;
}

std::int32_t APS5_VABI sceAudioPropagationSystemSetAttributes(AudioPropagationHandle system, const Attribute* attributes, std::uint32_t count) {
    auto& state = registry();
    std::lock_guard lock(state.mutex);
    if (!liveSystem(state, system)) return ErrorInvalidHandle;
    SystemState configuration{};
    if (!readSystemState(system, configuration) || configuration.magic != SystemMagic) return ErrorInvalidHandle;
    const auto flags = configuration.flags;
    std::int32_t result = 0;
    const auto validation = withValidatedAttributes(attributes, count, __func__, [&](const Attribute* validated, std::uint32_t validatedCount) {
        auto& sysAttr = state.systemAttrs[system];
        for (std::uint32_t index = 0; index < validatedCount && result == 0; ++index) {
            const auto& attribute = validated[index];
            if (attribute.id == RoomAttribute) {
                AudioPropagationHandle room = 0;
                if (!copyGuestIn(room, static_cast<const AudioPropagationHandle*>(attribute.value))) {
                    result = ErrorNullPointer;
                } else if (room != 0 && !isRoomInSystem(state, room, system)) {
                    result = ErrorInvalidHandle;
                } else {
                    sysAttr.room = room;
                }
            } else if (attribute.id == 0x20001 && (flags & 4u) != 0) {
                float value = 0.0f;
                if (!copyGuestIn(value, static_cast<const float*>(attribute.value))) {
                    result = ErrorNullPointer;
                } else if (!(value >= 0.0f && value <= 1.0f)) {
                    result = ErrorInvalidArgument;
                } else {
                    sysAttr.gateValue = value;
                }
            } else {
                result = ErrorInvalidArgument;
            }
        }
    });
    return validation != 0 ? validation : result;
}

std::int32_t APS5_VABI sceAudioPropagationSystemRegisterMaterial(AudioPropagationHandle system, const AudioPropagationStructDescriptor* material, AudioPropagationHandle* outMaterial) {
    auto& state = registry();
    std::lock_guard lock(state.mutex);
    if (!liveSystem(state, system)) return ErrorInvalidHandle;
    if (!material || !outMaterial) return ErrorNullPointer;
    AudioPropagationStructDescriptor descriptor{};
    if (!copyGuestIn(descriptor, material)) return ErrorNullPointer;
    if (descriptor.id != MaterialId || descriptor.size != MaterialSize) return ErrorInvalidDescriptor;
    std::array<std::uint8_t, MaterialSize> raw{};
    if (!copyGuestInBytes(raw.data(), material, raw.size())) return ErrorNullPointer;
    std::array<float, 16> record{};
    std::memcpy(record.data(), raw.data(), raw.size());
    MaterialState materialState{};
    std::copy(record.begin() + 8, record.begin() + 14, materialState.absorption.begin());
    materialState.uniform = std::all_of(materialState.absorption.begin(), materialState.absorption.end(), [&](float value) { return value == materialState.absorption[0]; });
    const bool safeAbsorption = std::all_of(materialState.absorption.begin(), materialState.absorption.end(), [](float value) {
        return std::isfinite(value) && std::fabs(value) <= 1e6f;
    });
    if (!materialState.uniform && safeAbsorption) {
        materialState.spectrum = Dsp::buildFilterSpectrum(materialState.absorption);
    }
    std::memcpy(materialState.opaque.data(), raw.data() + 0x10, materialState.opaque.size());
    std::memcpy(materialState.parameters.data(), raw.data() + 0x20, materialState.parameters.size());
    auto& slots = state.systemMaterialSlots[system];
    const auto freeSlot = std::find(slots.begin(), slots.end(), 0);
    if (freeSlot == slots.end()) return ErrorLimitReached;
    const std::size_t slotIndex = static_cast<std::size_t>(freeSlot - slots.begin());
    const auto handle = createObjectLocked(state, system, Kind::Material, outMaterial, __func__);
    if (handle == 0) return ErrorNullPointer;
    slots[slotIndex] = handle;
    materialState.index = static_cast<std::uint32_t>(slotIndex);
    state.materials[handle] = std::move(materialState);
    return 0;
}

std::int32_t APS5_VABI sceAudioPropagationSystemUnregisterMaterial(AudioPropagationHandle material) {
    auto& state = registry();
    std::lock_guard lock(state.mutex);
    const auto orphan = state.orphans.find(material);
    if (orphan != state.orphans.end() && orphan->second.kind == Kind::Material) {
        state.orphans.erase(orphan);
        return 0;
    }
    const auto found = state.objects.find(material);
    if (found == state.objects.end() || found->second.kind != Kind::Material || !liveSystem(state, found->second.system)) return ErrorInvalidHandle;
    const auto slotsIt = state.systemMaterialSlots.find(found->second.system);
    if (slotsIt != state.systemMaterialSlots.end()) {
        for (auto& slot : slotsIt->second) {
            if (slot == material) slot = 0;
        }
    }
    state.materials.erase(material);
    state.objects.erase(material);
    return 0;
}

std::int32_t APS5_VABI sceAudioPropagationSystemGetRays(AudioPropagationHandle system, void* rays, std::uint32_t* count) {
    auto& state = registry();
    std::lock_guard lock(state.mutex);
    if (!liveSystem(state, system)) return ErrorInvalidHandle;
    if (rays == nullptr) return ErrorNullPointer;
    const auto countResult = checkedRayCount(count, SystemRayCount, __func__);
    if (countResult != 0) return countResult;
    const auto validation = validateRays(rays, SystemRayCount);
    if (validation != 0) return validation;
    SystemState configuration{};
    if (!readSystemState(system, configuration) || configuration.magic != SystemMagic) return ErrorInvalidHandle;
    const auto slotsIt = state.systemSourceSlots.find(system);
    for (std::uint32_t index = 0; index < configuration.maxSources; ++index) {
        std::array<float, 3> origin{};
        std::array<float, 3> direction{};
        AudioPropagationHandle source = 0;
        if (slotsIt != state.systemSourceSlots.end() && index < slotsIt->second.size()) source = slotsIt->second[index];
        if (source != 0) {
            const auto& info = state.sources.at(source).info;
            const float x = info.position[0];
            const float y = info.position[1];
            const float z = info.position[2];
            float length = std::sqrt(x * x + y * y + z * z);
            if (length < 1.1920928955078125e-07f) length = 1.0f;
            direction = {x / length, y / length, z / length};
        }
        auto* base = static_cast<std::byte*>(rays) + static_cast<std::size_t>(index) * RaySize;
        const auto written = writeRayFields(base, origin, direction);
        if (written != 0) return written;
    }
    if (!copyGuestOut(count, configuration.maxSources)) return ErrorNullPointer;
    return 0;
}
std::int32_t APS5_VABI sceAudioPropagationSystemSetRays(AudioPropagationHandle system, const void* rays, std::uint32_t count) {
    auto& state = registry();
    std::lock_guard lock(state.mutex);
    if (!liveSystem(state, system)) return ErrorInvalidHandle;
    if (rays == nullptr) return ErrorNullPointer;
    if (count == 0) return ErrorInvalidArgument;
    return validateRays(rays, count);
}

std::int32_t APS5_VABI sceAudioPropagationRoomCreate(AudioPropagationHandle system, AudioPropagationHandle* outRoom) {
    auto& state = registry();
    std::lock_guard lock(state.mutex);
    if (!liveSystem(state, system)) return ErrorInvalidHandle;
    if (!outRoom) return ErrorNullPointer;
    auto& slots = state.systemRoomSlots[system];
    const auto freeSlot = std::find(slots.begin(), slots.end(), 0);
    if (freeSlot == slots.end()) return ErrorLimitReached;
    const auto handle = createObjectLocked(state, system, Kind::Room, outRoom, __func__);
    if (handle == 0) return ErrorNullPointer;
    *freeSlot = handle;
    return 0;
}

std::int32_t APS5_VABI sceAudioPropagationRoomDestroy(AudioPropagationHandle system, AudioPropagationHandle room) {
    return destroyObject(system, room, Kind::Room);
}

std::int32_t APS5_VABI sceAudioPropagationPortalCreate(AudioPropagationHandle system, const PortalParams* params, AudioPropagationHandle* outPortal) {
    auto& state = registry();
    std::lock_guard lock(state.mutex);
    if (!liveSystem(state, system)) return ErrorInvalidHandle;
    if (!params || !outPortal) return ErrorNullPointer;
    PortalParams localParams{};
    if (!copyGuestIn(localParams, params)) return ErrorNullPointer;
    if (localParams.desc.id != PortalParamsId || localParams.desc.size != PortalParamsSize) return ErrorInvalidDescriptor;
    if (localParams.rows[3][0] < 0.0f || localParams.rows[3][1] < 0.0f || localParams.rows[3][2] < 0.0f) return ErrorInvalidArgument;
    for (const auto room : localParams.rooms) {
        if (!isRoomInSystem(state, room, system)) return ErrorInvalidHandle;
    }
    auto& slots = state.systemPortalSlots[system];
    const auto freeSlot = std::find(slots.begin(), slots.end(), 0);
    if (freeSlot == slots.end()) return ErrorLimitReached;
    const auto handle = createObjectLocked(state, system, Kind::Portal, outPortal, __func__);
    if (handle == 0) return ErrorNullPointer;
    *freeSlot = handle;
    PortalAttributes portalAttr{};
    portalAttr.rows[0] = {localParams.rows[0][0], localParams.rows[0][1], localParams.rows[0][2], localParams.rows[0][3]};
    portalAttr.rows[1] = {localParams.rows[3][0], localParams.rows[3][1], localParams.rows[3][2], localParams.rows[3][3]};
    portalAttr.rows[2] = {localParams.rows[1][0], localParams.rows[1][1], localParams.rows[1][2], localParams.rows[1][3]};
    portalAttr.rows[3] = {localParams.rows[2][0], localParams.rows[2][1], localParams.rows[2][2], localParams.rows[2][3]};
    portalAttr.position = {portalAttr.rows[0][0], portalAttr.rows[0][1], portalAttr.rows[0][2]};
    portalAttr.rooms = {localParams.rooms[0], localParams.rooms[1]};
    state.portalAttrs[handle] = portalAttr;
    return 0;
}

std::int32_t APS5_VABI sceAudioPropagationPortalDestroy(AudioPropagationHandle system, AudioPropagationHandle portal) {
    return destroyObject(system, portal, Kind::Portal);
}

std::int32_t APS5_VABI sceAudioPropagationPortalSetAttributes(AudioPropagationHandle portal, const Attribute* attributes, std::uint32_t count) {
    auto& state = registry();
    std::lock_guard lock(state.mutex);
    const auto found = state.objects.find(portal);
    if (found == state.objects.end() || found->second.kind != Kind::Portal || !liveSystem(state, found->second.system)) return ErrorInvalidHandle;
    const auto& obj = found->second;
    std::int32_t result = 0;
    const auto validation = withValidatedAttributes(attributes, count, __func__, [&](const Attribute* validated, std::uint32_t validatedCount) {
        for (std::uint32_t index = 0; index < validatedCount && result == 0; ++index) {
            const auto& attribute = validated[index];
            if (attribute.id != PortalRoomsAttribute) continue;
            std::array<AudioPropagationHandle, 2> rooms{};
            if (!copyGuestIn(rooms, static_cast<const decltype(rooms)*>(attribute.value))) {
                result = ErrorNullPointer;
                break;
            }
            for (const auto room : rooms) {
                if (room != 0 && !isRoomInSystem(state, room, obj.system)) {
                    result = ErrorInvalidHandle;
                    break;
                }
            }
        }
        if (result != 0) return;
        auto& portalAttr = state.portalAttrs[portal];
        for (std::uint32_t index = 0; index < validatedCount && result == 0; ++index) {
            const auto& attribute = validated[index];
            if (attribute.id == PortalRoomsAttribute) {
                std::array<AudioPropagationHandle, 2> rooms{};
                if (!copyGuestIn(rooms, static_cast<const decltype(rooms)*>(attribute.value))) {
                    result = ErrorNullPointer;
                } else {
                    portalAttr.rooms = rooms;
                }
                continue;
            }
            if (attribute.id >= PortalRowAttribute && attribute.id <= PortalRowAttribute + 4 && attribute.id != PortalRoomsAttribute) {
                std::array<float, 4> row{};
                if (!copyGuestIn(row, static_cast<const decltype(row)*>(attribute.value))) {
                    result = ErrorNullPointer;
                    continue;
                }
                if (attribute.id == 0x10002 && (row[0] < 0.0f || row[1] < 0.0f || row[2] < 0.0f)) {
                    result = ErrorInvalidArgument;
                    continue;
                }
                const std::size_t rowIndex = attribute.id == 0x10000 ? 0 : static_cast<std::size_t>(attribute.id - 0x10001);
                portalAttr.rows[rowIndex] = row;
                if (rowIndex == 0) portalAttr.position = {row[0], row[1], row[2]};
                continue;
            }
            if (attribute.id == PortalOpennessAttribute) {
                std::uint8_t value = 0;
                if (!copyGuestIn(value, static_cast<const std::uint8_t*>(attribute.value))) {
                    result = ErrorNullPointer;
                } else {
                    portalAttr.openness = value != 0 ? 1.0f : 0.0f;
                }
            }
        }
    });
    return validation != 0 ? validation : result;
}

std::int32_t APS5_VABI sceAudioPropagationSourceCreate(AudioPropagationHandle system, AudioPropagationHandle* outSource) {
    auto& state = registry();
    std::lock_guard lock(state.mutex);
    if (!liveSystem(state, system)) return ErrorInvalidHandle;
    if (!outSource) return ErrorNullPointer;
    auto& slots = state.systemSourceSlots[system];
    const auto freeSlot = std::find(slots.begin(), slots.end(), 0);
    if (freeSlot == slots.end()) return ErrorLimitReached;
    const auto slotIndex = static_cast<std::size_t>(freeSlot - slots.begin());
    SystemState configuration{};
    if (!readSystemState(system, configuration) || configuration.magic != SystemMagic) return ErrorInvalidHandle;
    const auto capacity = configuration.pathCapacityPerSource;
    AudioPropagationHandle source = 0;
    createObjectLocked(state, system, Kind::Source, &source, __func__);
    if (!copyGuestOut(outSource, source)) {
        state.objects.erase(source);
        return ErrorNullPointer;
    }
    SourceState created{};
    created.info = DefaultSourceInfo(system, capacity);
    created.pathHandles.resize(capacity);
    created.paths.resize(capacity);
    created.pathRenders.resize(capacity);
    std::array<float, 36> defaultAttrCoefficients{};
    const float zeroDirection[3]{0.0f, 0.0f, 0.0f};
    Dsp::ambisonicCoefficients(zeroDirection, defaultAttrCoefficients.data());
    for (auto& pathRender : created.pathRenders) {
        pathRender.attrOld = defaultAttrCoefficients;
        pathRender.attrNew = defaultAttrCoefficients;
    }
    std::uint32_t builtCount = 0;
    try {
        for (; builtCount < capacity; ++builtCount) {
            auto& handle = created.pathHandles[builtCount];
            createObjectLocked(state, system, Kind::Path, &handle, __func__, source, builtCount);
            created.paths[builtCount].data.desc = {PathId, sizeof(AudioPath)};
            created.paths[builtCount].data.flags = PathInvalid;
        }
        state.sources.emplace(source, std::move(created));
        slots[slotIndex] = source;
    } catch (...) {
        for (std::uint32_t idx = 0; idx < builtCount; ++idx) {
            state.objects.erase(created.pathHandles[idx]);
        }
        state.sources.erase(source);
        state.objects.erase(source);
        throw;
    }
    return 0;
}

std::int32_t APS5_VABI sceAudioPropagationSourceDestroy(AudioPropagationHandle system, AudioPropagationHandle source) {
    return destroyObject(system, source, Kind::Source);
}

std::int32_t APS5_VABI sceAudioPropagationSourceSetAttributes(AudioPropagationHandle source, const Attribute* attributes, std::uint32_t count) {
    auto& state = registry();
    std::lock_guard lock(state.mutex);
    const auto foundSource = state.objects.find(source);
    if (foundSource == state.objects.end() || foundSource->second.kind != Kind::Source || !liveSystem(state, foundSource->second.system)) return ErrorInvalidHandle;
    const auto system = foundSource->second.system;
    auto& sourceState = state.sources.at(source);
    SystemState configuration{};
    if (!readSystemState(system, configuration) || configuration.magic != SystemMagic) return ErrorInvalidHandle;
    const auto flags = configuration.flags;
    std::int32_t result = 0;
    const auto validation = withValidatedAttributes(attributes, count, __func__, [&](const Attribute* validated, std::uint32_t validatedCount) {
        for (std::uint32_t index = 0; index < validatedCount && result == 0; ++index) {
            const auto& attribute = validated[index];
            if (attribute.id > 12) {
                result = ErrorInvalidArgument;
            } else if (attribute.id == 6 && (flags & 0x21u) == 0) {
                result = ErrorInvalidArgument;
            } else if (attribute.id == 7) {
                AudioPropagationHandle room = 0;
                if (!copyGuestIn(room, static_cast<const AudioPropagationHandle*>(attribute.value))) {
                    result = ErrorNullPointer;
                } else if (room != 0 && !isRoomInSystem(state, room, system)) {
                    result = ErrorInvalidHandle;
                }
            } else if (attribute.id == 8) {
                validateId8Attribute(state, system, attribute, result, nullptr);
            } else if (attribute.id == 9) {
                std::uint32_t value = 0;
                if (!copyGuestIn(value, static_cast<const std::uint32_t*>(attribute.value))) {
                    result = ErrorNullPointer;
                } else if (value >= 2) {
                    result = ErrorInvalidArgument;
                }
            } else if (attribute.id == 10) {
                validateId10Attribute(state, system, attribute, result);
            } else if (attribute.id == 11) {
                if ((flags & 8u) == 0) {
                    result = ErrorInvalidArgument;
                } else {
                    validateId11Attribute(attribute, result, static_cast<std::uint32_t>(sourceState.pathHandles.size()));
                }
            } else if (attribute.id == 12) {
                if ((flags & 16u) == 0) {
                    result = ErrorInvalidArgument;
                } else {
                    validateId12Attribute(attribute, result, static_cast<std::uint32_t>(sourceState.pathHandles.size()));
                }
            }
        }
        if (result != 0) return;
        bool hasSourceInfoAttr = false;
        for (std::uint32_t index = 0; index < validatedCount; ++index) {
            if (validated[index].id <= 3) {
                hasSourceInfoAttr = true;
                break;
            }
        }
        if (hasSourceInfoAttr) {
            SourceInfo updated = sourceState.info;
            for (std::uint32_t index = 0; index < validatedCount; ++index) {
                if (validated[index].id > 3) continue;
                if (!StoreSourceAttribute(updated, validated[index])) {
                    result = ErrorNullPointer;
                    return;
                }
            }
            sourceState.info = updated;
        }
        for (std::uint32_t index = 0; index < validatedCount && result == 0; ++index) {
            const auto& attribute = validated[index];
            if (attribute.id == 7) {
                AudioPropagationHandle room = 0;
                if (!copyGuestIn(room, static_cast<const AudioPropagationHandle*>(attribute.value))) {
                    result = ErrorNullPointer;
                } else {
                    state.sourceRooms[source] = room;
                }
                continue;
            }
            if (attribute.id == 8) {
                validateId8Attribute(state, system, attribute, result, &sourceState.portals);
                if (result == 0) {
                    PortalListValue value{};
                    if (!copyGuestIn(value, static_cast<const PortalListValue*>(attribute.value))) {
                        result = ErrorNullPointer;
                    } else {
                        sourceState.portalsEnabled = value.enabled != 0;
                    }
                }
                continue;
            }
            if (attribute.id == 9) {
                std::uint32_t value = 0;
                if (!copyGuestIn(value, static_cast<const std::uint32_t*>(attribute.value))) {
                    result = ErrorNullPointer;
                } else {
                    sourceState.roomRelativeRays = value == 1;
                }
                continue;
            }
            if (attribute.id == 10) {
                continue;
            }
            if (attribute.id == 11) {
                applyId11Attribute(sourceState, attribute, result);
                continue;
            }
            if (attribute.id == 12) {
                applyId12Attribute(sourceState, attribute, result);
                continue;
            }
            if (attribute.id != 4) continue;
            PcmRecord pcm{};
            {
                const int savedErrno = errno;
                const bool copied = GuestCopyIn_nid_no_patch(&pcm, attribute.value, sizeof(pcm));
                errno = savedErrno;
                require(copied, __func__);
            }
            const auto frame = configuration.frameSamples;
            auto& render = sourceState.render;
            render.pending.resize(frame);
            render.pendingType = pcm.type;
            render.hasPending = true;
            if (pcm.data == nullptr || pcm.type > 1) {
                std::fill(render.pending.begin(), render.pending.end(), 0.0f);
                continue;
            }
            if (pcm.type == 1) {
                std::array<std::int16_t, 4096> raw{};
                const std::size_t samples = std::min<std::size_t>(std::min<std::size_t>(frame, pcm.sizeBytes / 2), raw.size());
                if (samples != 0) {
                    const int savedErrno = errno;
                    const bool read = GuestCopyIn_nid_no_patch(raw.data(), pcm.data, samples * 2);
                    errno = savedErrno;
                    if (!read) {
                        std::fill(render.pending.begin(), render.pending.end(), 0.0f);
                        throw std::runtime_error(std::string(__func__) + ": the source PCM could not be read");
                    }
                    Dsp::convertS16ToF32(raw.data(), render.pending.data(), samples);
                }
                if (samples < frame) {
                    std::fill(render.pending.begin() + static_cast<std::ptrdiff_t>(samples), render.pending.end(), 0.0f);
                }
            } else {
                const std::size_t samples = std::min<std::size_t>(frame, pcm.sizeBytes / 4);
                if (samples != 0) {
                    const int savedErrno = errno;
                    const bool read = GuestCopyIn_nid_no_patch(render.pending.data(), pcm.data, samples * 4);
                    errno = savedErrno;
                    if (!read) {
                        std::fill(render.pending.begin(), render.pending.end(), 0.0f);
                        throw std::runtime_error(std::string(__func__) + ": the source PCM could not be read");
                    }
                }
                if (samples < frame) {
                    std::fill(render.pending.begin() + static_cast<std::ptrdiff_t>(samples), render.pending.end(), 0.0f);
                }
            }
        }
    });
    return validation != 0 ? validation : result;
}
std::int32_t APS5_VABI sceAudioPropagationSourceGetAudioPathCount(AudioPropagationHandle source, std::uint32_t* count) {
    auto& state = registry();
    std::lock_guard lock(state.mutex);
    const auto found = state.objects.find(source);
    if (found == state.objects.end() || found->second.kind != Kind::Source || !liveSystem(state, found->second.system)) return ErrorInvalidHandle;
    require(count != nullptr, __func__);
    const auto capacity = static_cast<std::uint32_t>(state.sources.at(source).pathHandles.size());
    if (!copyGuestOut(count, capacity)) return ErrorNullPointer;
    return 0;
}

std::int32_t APS5_VABI sceAudioPropagationSourceGetAudioPath(AudioPropagationHandle source, std::uint32_t index, AudioPropagationHandle* outPath) {
    auto& state = registry();
    std::lock_guard lock(state.mutex);
    const auto found = state.objects.find(source);
    if (found == state.objects.end() || found->second.kind != Kind::Source || !liveSystem(state, found->second.system)) return ErrorInvalidHandle;
    if (!outPath) return ErrorNullPointer;
    const auto& owned = state.sources.at(source).pathHandles;
    if (index >= owned.size()) return ErrorInvalidArgument;
    if (!copyGuestOut(outPath, owned[index])) return ErrorNullPointer;
    return 0;
}

std::int32_t APS5_VABI sceAudioPropagationSourceQueryAudioPaths(AudioPropagationHandle source, std::uint64_t* paths, std::size_t size) {
    auto& state = registry();
    std::lock_guard lock(state.mutex);
    const auto found = state.objects.find(source);
    if (found == state.objects.end() || found->second.kind != Kind::Source || !liveSystem(state, found->second.system)) return ErrorInvalidHandle;
    if (!paths) return ErrorNullPointer;
    const auto& owned = state.sources.at(source).pathHandles;
    const std::size_t writable = std::min(size / sizeof(std::uint64_t), owned.size());
    for (std::size_t index = 0; index < writable; ++index) {
        if (!copyGuestOut(paths + index, owned[index])) return ErrorNullPointer;
    }
    return static_cast<int>(owned.size());
}

std::int32_t APS5_VABI sceAudioPropagationPathGetNumPoints(AudioPropagationHandle path, std::uint32_t* count) {
    auto& state = registry();
    std::lock_guard lock(state.mutex);
    const auto found = state.objects.find(path);
    if (found == state.objects.end() || found->second.kind != Kind::Path || !liveSystem(state, found->second.system)) return ErrorInvalidHandle;
    if (count == nullptr) return ErrorNullPointer;
    if (!copyGuestOut(count, std::uint32_t{3})) return ErrorNullPointer;
    return 0;
}

std::int32_t APS5_VABI sceAudioPropagationSourceGetRays(AudioPropagationHandle source, void* rays, std::uint32_t* count) {
    auto& state = registry();
    std::lock_guard lock(state.mutex);
    const auto foundSource = state.objects.find(source);
    if (foundSource == state.objects.end() || foundSource->second.kind != Kind::Source || !liveSystem(state, foundSource->second.system)) return ErrorInvalidHandle;
    const auto system = foundSource->second.system;
    if (rays == nullptr) return ErrorNullPointer;
    const auto countResult = checkedRayCount(count, SourceRayCount, __func__);
    if (countResult != 0) return countResult;
    const auto validation = validateRays(rays, SourceRayCount);
    if (validation != 0) return validation;
    auto& sourceState = state.sources.at(source);
    sourceState.rayPointer = rays;
    std::array<float, 3> origin{sourceState.info.position[0], sourceState.info.position[1], sourceState.info.position[2]};
    if (sourceState.roomRelativeRays) {
        const AudioPropagationHandle sourceRoom = state.sourceRooms.contains(source) ? state.sourceRooms.at(source) : 0;
        const auto systemAttrIt = state.systemAttrs.find(system);
        const AudioPropagationHandle systemRoom = systemAttrIt != state.systemAttrs.end() ? systemAttrIt->second.room : 0;
        if (sourceRoom != systemRoom) origin = {0.0f, 0.0f, 0.0f};
    }
    constexpr std::array<std::array<float, 3>, SourceRayCount> directions{{
        {1.0f, 0.0f, 0.0f},
        {-1.0f, 0.0f, 0.0f},
        {0.0f, 1.0f, 0.0f},
        {0.0f, -1.0f, 0.0f},
        {0.0f, 0.0f, 1.0f},
        {0.0f, 0.0f, -1.0f},
    }};
    for (std::uint32_t index = 0; index < SourceRayCount; ++index) {
        auto* base = static_cast<std::byte*>(rays) + static_cast<std::size_t>(index) * RaySize;
        const auto written = writeRayFields(base, origin, directions[index]);
        if (written != 0) return written;
    }
    if (!copyGuestOut(count, SourceRayCount)) return ErrorNullPointer;
    return 0;
}
std::int32_t APS5_VABI sceAudioPropagationSourceCalculateAudioPaths(AudioPropagationHandle source, const void* rays, std::uint32_t rayCount, std::uint32_t reflectionOrder, void* paths, std::uint32_t pathCount) {
    auto& state = registry();
    std::lock_guard lock(state.mutex);
    const auto found = state.objects.find(source);
    if (found == state.objects.end() || found->second.kind != Kind::Source || !liveSystem(state, found->second.system)) return ErrorInvalidHandle;
    if (!rays || !paths) return ErrorNullPointer;
    if (rayCount != SourceRayCount) return ErrorInvalidArgument;
    if (reflectionOrder == 0 || pathCount == 0) return ErrorInvalidArgument;
    auto* outputs = static_cast<std::byte*>(paths);
    for (std::uint32_t index = 0; index < pathCount; ++index) {
        auto* output = outputs + static_cast<std::size_t>(index) * sizeof(AudioPath);
        AudioPropagationStructDescriptor desc{};
        if (!copyGuestIn(desc, reinterpret_cast<const AudioPropagationStructDescriptor*>(output))) return ErrorNullPointer;
        if (desc.id != PathId || desc.size != sizeof(AudioPath)) return ErrorInvalidDescriptor;
        std::uint32_t pointCount = 0;
        if (!copyGuestIn(pointCount, reinterpret_cast<const std::uint32_t*>(output + offsetof(AudioPath, pointCount)))) return ErrorNullPointer;
        if (pointCount > MaxPathPoints) return ErrorInvalidDescriptor;
        for (std::uint32_t pointIndex = 0; pointIndex < pointCount; ++pointIndex) {
            AudioPropagationStructDescriptor pointDesc{};
            const auto* point = output + offsetof(AudioPath, points) + static_cast<std::size_t>(pointIndex) * sizeof(PathPoint);
            if (!copyGuestIn(pointDesc, reinterpret_cast<const AudioPropagationStructDescriptor*>(point))) return ErrorNullPointer;
            if (pointDesc.id != PathPointId || pointDesc.size != sizeof(PathPoint)) return ErrorInvalidDescriptor;
        }
    }
    struct RayData {
        std::array<float, 3> point{};
        std::array<float, 3> normal{};
        AudioPropagationHandle material = 0;
    };
    const auto& sourceState = state.sources.at(source);
    std::array<RayData, SourceRayCount> rayData{};
    for (std::uint32_t index = 0; index < SourceRayCount; ++index) {
        const auto* base = static_cast<const std::byte*>(rays) + static_cast<std::size_t>(index) * RaySize;
        Ray ray{};
        if (!copyGuestIn(ray, reinterpret_cast<const Ray*>(base))) return ErrorNullPointer;
        if (ray.desc.id != RayId || ray.desc.size != RaySize) return ErrorInvalidDescriptor;
        if (sourceState.rayPointer != rays) return ErrorInvalidArgument;
        if (!copyGuestIn(rayData[index].normal, reinterpret_cast<const std::array<float, 3>*>(base + 0x40))) return ErrorNullPointer;
        if (!copyGuestIn(rayData[index].point, reinterpret_cast<const std::array<float, 3>*>(base + 0x30))) return ErrorNullPointer;
        if (!copyGuestIn(rayData[index].material, reinterpret_cast<const AudioPropagationHandle*>(base + 0x50))) return ErrorNullPointer;
        for (const float value : rayData[index].normal) {
            if (!std::isfinite(value)) return ErrorInvalidArgument;
        }
        for (const float value : rayData[index].point) {
            if (!std::isfinite(value)) return ErrorInvalidArgument;
        }
    }
    if (reflectionOrder > 2) return ErrorInvalidArgument;
    const std::uint32_t minimumPaths = reflectionOrder == 1 ? 6u : 36u;
    if (pathCount < minimumPaths) return ErrorInvalidArgument;

    const AudioPropagationHandle system = found->second.system;
    const auto& info = sourceState.info;
    const std::array<float, 3> sourcePosition{info.position[0], info.position[1], info.position[2]};
    const std::array<float, 3> listener{};
    const std::uint32_t initialFlags = sourceState.portals.empty() ? 0u : PathPortal;

    for (std::uint32_t index = 0; index < pathCount; ++index) {
        auto* output = outputs + static_cast<std::size_t>(index) * sizeof(AudioPath);
        AudioPath path{};
        if (!copyGuestIn(path, reinterpret_cast<const AudioPath*>(output))) return ErrorNullPointer;
        path.points[0].material = 0;
        path.points[0].position[0] = sourcePosition[0];
        path.points[0].position[1] = sourcePosition[1];
        path.points[0].position[2] = sourcePosition[2];
        path.pointCount = 0;
        path.flags = initialFlags;
        if (!copyGuestOut(reinterpret_cast<AudioPath*>(output), path)) return ErrorNullPointer;
    }

    const auto reflectPoint = [](const std::array<float, 3>& position, const RayData& plane) {
        const float dx = position[0] - plane.point[0];
        const float dy = position[1] - plane.point[1];
        const float dz = position[2] - plane.point[2];
        const float factor = -2.0f * (dx * plane.normal[0] + dy * plane.normal[1] + dz * plane.normal[2]);
        return std::array<float, 3>{
            position[0] + factor * plane.normal[0],
            position[1] + factor * plane.normal[1],
            position[2] + factor * plane.normal[2],
        };
    };
    const auto intersect = [](const std::array<float, 3>& next, const std::array<float, 3>& image, const RayData& plane, std::array<float, 3>& result) {
        const float dx = next[0] - image[0];
        const float dy = next[1] - image[1];
        const float dz = next[2] - image[2];
        const float denominator = dx * plane.normal[0] + dy * plane.normal[1] + dz * plane.normal[2];
        if (denominator == 0.0f) return false;
        const float nx = next[0] - plane.point[0];
        const float ny = next[1] - plane.point[1];
        const float nz = next[2] - plane.point[2];
        const float t = (nx * plane.normal[0] + ny * plane.normal[1] + nz * plane.normal[2]) / denominator;
        if (t < 0.0f || t > 1.0f) return false;
        result = {
            next[0] + t * (image[0] - next[0]),
            next[1] + t * (image[1] - next[1]),
            next[2] + t * (image[2] - next[2]),
        };
        return true;
    };
    const auto emit = [&](std::uint32_t outputIndex, const std::uint32_t* planeOrder, const std::array<float, 3>* imageOrder, std::uint32_t lastIndex) {
        auto* output = outputs + static_cast<std::size_t>(outputIndex) * sizeof(AudioPath);
        AudioPath path{};
        if (!copyGuestIn(path, reinterpret_cast<const AudioPath*>(output))) return false;
        path.pointCount = lastIndex + 1;
        path.points[lastIndex].material = 0;
        path.points[lastIndex].gain = 1.0f;
        path.points[lastIndex].position[0] = listener[0];
        path.points[lastIndex].position[1] = listener[1];
        path.points[lastIndex].position[2] = listener[2];
        std::memset(path.points[lastIndex].opaque, 0, 4);
        std::array<float, 3> next = listener;
        bool valid = true;
        for (std::uint32_t step = 0; step < lastIndex - 1; ++step) {
            const std::uint32_t pointIndex = lastIndex - 1 - step;
            const RayData& plane = rayData[planeOrder[step]];
            auto& point = path.points[pointIndex];
            point.material = plane.material;
            point.gain = 1.0f;
            std::array<float, 3> result{};
            if (!intersect(next, imageOrder[step], plane, result)) {
                valid = false;
                break;
            }
            point.position[0] = result[0];
            point.position[1] = result[1];
            point.position[2] = result[2];
            next = result;
        }
        if (!valid) {
            path.pointCount = 0;
            path.flags |= PathInvalid;
        }
        return copyGuestOut(reinterpret_cast<AudioPath*>(output), path);
    };

    std::uint32_t emitted = 0;
    for (std::uint32_t index = 0; index < SourceRayCount; ++index) {
        const std::uint32_t planeOrder[1]{index};
        const std::array<float, 3> imageOrder[1]{reflectPoint(sourcePosition, rayData[index])};
        if (!emit(emitted, planeOrder, imageOrder, 2)) return ErrorNullPointer;
        ++emitted;
    }
    if (reflectionOrder == 2) {
        for (std::uint32_t second = 0; second < SourceRayCount; ++second) {
            const auto imageSecond = reflectPoint(sourcePosition, rayData[second]);
            for (std::uint32_t first = 0; first < SourceRayCount; ++first) {
                if (first == second) continue;
                const std::uint32_t planeOrder[2]{first, second};
                const std::array<float, 3> imageOrder[2]{reflectPoint(imageSecond, rayData[first]), imageSecond};
                if (!emit(emitted, planeOrder, imageOrder, 3)) return ErrorNullPointer;
                ++emitted;
            }
        }
    }

    for (std::uint32_t index = emitted; index < pathCount; ++index) {
        auto* output = outputs + static_cast<std::size_t>(index) * sizeof(AudioPath);
        AudioPath path{};
        if (!copyGuestIn(path, reinterpret_cast<const AudioPath*>(output))) return ErrorNullPointer;
        path.pointCount = 0;
        path.flags |= PathInvalid;
        if (!copyGuestOut(reinterpret_cast<AudioPath*>(output), path)) return ErrorNullPointer;
    }

    const AudioPropagationHandle sourceRoom = state.sourceRooms.contains(source) ? state.sourceRooms.at(source) : 0;
    const auto systemAttrIt = state.systemAttrs.find(system);
    const AudioPropagationHandle destinationRoom = systemAttrIt != state.systemAttrs.end() ? systemAttrIt->second.room : 0;
    if (sourceState.portals.empty() && sourceRoom != destinationRoom) {
        for (std::uint32_t index = 0; index < emitted; ++index) {
            auto* output = outputs + static_cast<std::size_t>(index) * sizeof(AudioPath);
            AudioPath path{};
            if (!copyGuestIn(path, reinterpret_cast<const AudioPath*>(output))) return ErrorNullPointer;
            path.flags |= PathInvalid;
            if (!copyGuestOut(reinterpret_cast<AudioPath*>(output), path)) return ErrorNullPointer;
        }
    }
    return 0;
}

std::int32_t setAudioPathLocked(Registry& state, AudioPropagationHandle path, const AudioPath* data, float gain) {
    const auto found = state.objects.find(path);
    if (found == state.objects.end() || found->second.kind != Kind::Path || !liveSystem(state, found->second.system)) return ErrorInvalidHandle;
    if (!data) return ErrorNullPointer;
    const auto gainResult = validatePathGain(gain);
    if (gainResult != 0) return gainResult;
    AudioPath replacement{};
    if (!copyGuestIn(replacement, data)) return ErrorNullPointer;
    const auto envelope = validatePathEnvelope(replacement);
    if (envelope != 0) return envelope;
    SystemState configuration{};
    if (!readSystemState(found->second.system, configuration) || configuration.magic != SystemMagic) return ErrorInvalidHandle;
    auto& sourceState = state.sources.at(found->second.parentSource);
    const auto slot = found->second.pathSlot;
    sourceState.paths[slot].data.flags = replacement.flags;
    if ((replacement.flags & PathInvalid) != 0) {
        sourceState.paths[slot].gain *= gain;
        const PathState updated = sourceState.paths[slot];
        sourceState.pathRenders[slot] = buildPathRender(state, sourceState, slot, configuration, updated);
        return 0;
    }
    const auto body = validatePathBody(state, found->second.system, replacement);
    if (body != 0) return body;
    const PathState updated{replacement, gain};
    const PathRender render = buildPathRender(state, sourceState, slot, configuration, updated);
    commitPathUpdate(sourceState, {slot, updated, render});
    return 0;
}

std::int32_t APS5_VABI sceAudioPropagationSourceSetAudioPaths(AudioPropagationHandle source, const void* entries, std::uint32_t count) {
    auto& state = registry();
    std::lock_guard lock(state.mutex);
    const auto sourceSystem = requireObject(state, source, Kind::Source, __func__).system;
    if (!entries) return ErrorNullPointer;
    if (count == 0) return ErrorInvalidArgument;
    struct PendingEntry {
        AudioPropagationHandle path;
        float gain;
        AudioPath data;
    };
    std::vector<PendingEntry> pending;
    pending.reserve(count);
    for (std::uint32_t index = 0; index < count; ++index) {
        PathEntry entry{};
        if (!copyGuestIn(entry, static_cast<const PathEntry*>(entries) + index)) return ErrorNullPointer;
        if (entry.desc.id != PathEntryId || entry.desc.size != PathEntrySize) return ErrorInvalidDescriptor;
        if (!entry.data) return ErrorNullPointer;
        const auto gainResult = validatePathGain(entry.gain);
        if (gainResult != 0) return gainResult;
        AudioPath replacement{};
        if (!copyGuestIn(replacement, entry.data)) return ErrorNullPointer;
        for (std::uint32_t pointIndex = 0; pointIndex < replacement.pointCount && pointIndex < MaxPathPoints; ++pointIndex) {
            const auto& point = replacement.points[pointIndex];
            if (!std::isfinite(point.position[0]) || !std::isfinite(point.position[1]) || !std::isfinite(point.position[2])) return ErrorInvalidArgument;
        }
        pending.push_back({entry.path, entry.gain, replacement});
    }
    {
        std::unordered_map<AudioPropagationHandle, PathState> simulated;
        for (const auto& item : pending) {
            const auto found = state.objects.find(item.path);
            if (found == state.objects.end() || found->second.kind != Kind::Path || !liveSystem(state, found->second.system)) break;
            if (validatePathEnvelope(item.data) != 0) break;
            auto& targetSource = state.sources.at(found->second.parentSource);
            const auto slot = found->second.pathSlot;
            auto currentIt = simulated.find(item.path);
            PathState current = currentIt != simulated.end() ? currentIt->second : targetSource.paths[slot];
            PathState candidate{};
            if ((item.data.flags & PathInvalid) != 0) {
                current.data.flags = item.data.flags;
                current.gain *= item.gain;
                candidate = current;
            } else {
                if (validatePathBody(state, found->second.system, item.data) != 0) break;
                candidate = {item.data, item.gain};
            }
            SystemState configuration{};
            if (!readSystemState(found->second.system, configuration) || configuration.magic != SystemMagic) break;
            (void)buildPathRender(state, targetSource, slot, configuration, candidate);
            simulated[item.path] = candidate;
        }
    }
    for (const auto& item : pending) {
        const auto result = setAudioPathLocked(state, item.path, &item.data, item.gain);
        if (result < 0) return result;
    }
    return 0;
}

std::int32_t APS5_VABI sceAudioPropagationSourceSetAudioPath(AudioPropagationHandle path, const AudioPath* data, float gain) {
    auto& state = registry();
    std::lock_guard lock(state.mutex);
    return setAudioPathLocked(state, path, data, gain);
}

std::int32_t APS5_VABI sceAudioPropagationSourceRender(AudioPropagationHandle system, RenderInfo* infos, std::uint32_t count) {
    auto& state = registry();
    std::lock_guard lock(state.mutex);
    if (!liveSystem(state, system)) return ErrorInvalidHandle;
    if (infos == nullptr) return ErrorNullPointer;
    if (count == 0) return ErrorInvalidArgument;
    SystemState configuration{};
    if (!readSystemState(system, configuration) || configuration.magic != SystemMagic) return ErrorInvalidHandle;
    if (count > configuration.maxSources || count > 64) return ErrorInvalidArgument;
    struct ValidatedRender {
        RenderInfo info{};
        SourceState* sourceState = nullptr;
    };
    std::array<RenderInfo, 64> rawInfos{};
    bool bulkRead = false;
    {
        const int savedErrno = errno;
        bulkRead = GuestCopyIn_nid_no_patch(rawInfos.data(), infos, static_cast<std::size_t>(count) * sizeof(RenderInfo));
        errno = savedErrno;
    }
    const auto requiredBytesFor = [&](const RenderInfo& info) -> std::uint64_t {
        const std::uint64_t frame = configuration.frameSamples;
        switch (info.format) {
        case 0: return frame * 16;
        case 1: return frame * 36;
        case 2: return frame * 64;
        case 3: return 0;
        case 4:
        case 5: return frame * 32;
        case 6: return frame * 100;
        case 7: return frame * 144;
        case 8:
        case 9: return frame * static_cast<std::uint64_t>(info.channelCount) * 4;
        default: return 0;
        }
    };
    std::array<ValidatedRender, 64> validated{};
    for (std::uint32_t index = 0; index < count; ++index) {
        RenderInfo info{};
        if (bulkRead) {
            info = rawInfos[index];
        } else if (!copyGuestIn(info, infos + index)) {
            return ErrorNullPointer;
        }
        if (info.output == nullptr) return ErrorNullPointer;
        const auto foundSource = state.objects.find(info.source);
        if (foundSource == state.objects.end() || foundSource->second.kind != Kind::Source || foundSource->second.system != system || !liveSystem(state, system)) return ErrorInvalidHandle;
        if (info.format >= 10) return ErrorInvalidFormat;
        if (info.outputSize < requiredBytesFor(info)) return ErrorInsufficientMemory;
        validated[index] = {info, &state.sources.at(info.source)};
    }
    const std::uint32_t frame = configuration.frameSamples;
    auto& scratch = renderScratch();
    for (std::uint32_t index = 0; index < count; ++index) {
        const auto& info = validated[index].info;
        auto& sourceState = *validated[index].sourceState;
        auto& source = sourceState.render;
        if (info.output == nullptr) return ErrorNullPointer;
        if (info.desc.id != RenderInfoId || info.desc.size != RenderInfoSize) return ErrorInvalidDescriptor;
        if ((info.format == 6 || info.format == 7) && (configuration.flags & 2u) == 0) return ErrorInvalidArgument;
        if (info.format == 8 || info.format == 9) {
            if (info.channelCount < 1 || info.channelCount > 36) return ErrorInvalidArgument;
        }
        if (info.outputSize < requiredBytesFor(info)) return ErrorInvalidArgument;
        if (info.format == 3) {
            if (!copyGuestOut(&(infos + index)->channelCount, std::uint32_t{0})) return ErrorNullPointer;
            return ErrorInvalidArgument;
        }
        std::uint32_t renderChannels = 0;
        bool interleaved = false;
        bool writeEnabled = true;
        switch (info.format) {
        case 0: renderChannels = 4; break;
        case 1: renderChannels = 9; break;
        case 2: renderChannels = 16; break;
        case 4: renderChannels = 8; interleaved = true; break;
        case 5: renderChannels = 8; interleaved = true; break;
        case 6: renderChannels = 25; break;
        case 7: renderChannels = 36; break;
        case 8: renderChannels = info.channelCount; interleaved = true; writeEnabled = (configuration.flags & 8u) != 0; break;
        case 9: renderChannels = info.channelCount; writeEnabled = (configuration.flags & 8u) != 0; break;
        default: break;
        }
        const auto hasNonZero = [](const auto& values) {
            for (const float value : values) {
                if (value != 0.0f) return true;
            }
            return false;
        };
        bool anyActive = false;
        for (const auto& path : sourceState.pathRenders) {
            if (path.active && path.unsupported) throw std::runtime_error(std::string(__func__) + ": rendering " + path.unsupported + " is not measured");
            if (path.active || path.weightApplied != 0.0f || path.weightTarget != 0.0f ||
                hasNonZero(path.ambApplied) || hasNonZero(path.ambTarget) ||
                hasNonZero(path.panApplied) || hasNonZero(path.panTarget)) {
                anyActive = true;
            }
        }
        const std::uint64_t start = source.written;
        const std::size_t ringStart = static_cast<std::size_t>(start & (HistorySize - 1));
        const std::size_t firstPart = std::min<std::size_t>(frame, HistorySize - ringStart);
        if (source.hasPending) {
            if (source.history.empty()) source.history.assign(HistorySize, 0.0f);
            const std::size_t copyCount = std::min<std::size_t>(frame, source.pending.size());
            const std::size_t firstCopy = std::min(firstPart, copyCount);
            if (firstCopy != 0) std::memcpy(source.history.data() + ringStart, source.pending.data(), firstCopy * sizeof(float));
            if (firstCopy < firstPart) std::memset(source.history.data() + ringStart + firstCopy, 0, (firstPart - firstCopy) * sizeof(float));
            if (firstPart < frame) {
                const std::size_t remFrame = frame - firstPart;
                const std::size_t remCopy = copyCount > firstPart ? copyCount - firstPart : 0;
                if (remCopy != 0) std::memcpy(source.history.data(), source.pending.data() + firstPart, remCopy * sizeof(float));
                if (remCopy < remFrame) std::memset(source.history.data() + remCopy, 0, (remFrame - remCopy) * sizeof(float));
            }
            source.hasPending = false;
        } else if (!source.history.empty()) {
            std::memset(source.history.data() + ringStart, 0, firstPart * sizeof(float));
            if (firstPart < frame) std::memset(source.history.data(), 0, (frame - firstPart) * sizeof(float));
        }
        source.written += frame;
        if (anyActive && writeEnabled && renderChannels != 0) {
            const std::size_t mixBytes = static_cast<std::size_t>(frame) * renderChannels * sizeof(float);
            {
                const int savedErrno = errno;
                const bool read = GuestCopyIn_nid_no_patch(scratch.mix.data(), info.output, mixBytes);
                errno = savedErrno;
                require(read, __func__);
            }
            const bool useAttr11 = (configuration.flags & 8u) != 0;
            for (auto& path : sourceState.pathRenders) {
                if (!path.active && path.weightApplied == 0.0f && path.weightTarget == 0.0f &&
                    !hasNonZero(path.ambApplied) && !hasNonZero(path.panApplied)) {
                    continue;
                }
                std::array<float, 36> from{};
                std::array<float, 36> to{};
                if (useAttr11) {
                    for (std::uint32_t channel = 0; channel < renderChannels; ++channel) {
                        from[channel] = path.weightApplied * path.attrOld[channel];
                        to[channel] = path.weightTarget * path.attrNew[channel];
                    }
                } else if (info.format == 4 || info.format == 5) {
                    static constexpr std::array<std::uint32_t, 8> panOrder4{0, 1, 2, 3, 4, 5, 6, 7};
                    static constexpr std::array<std::uint32_t, 8> panOrder5{0, 1, 2, 3, 6, 7, 4, 5};
                    const auto& order = info.format == 5 ? panOrder5 : panOrder4;
                    for (std::uint32_t channel = 0; channel < 8; ++channel) {
                        from[channel] = path.panApplied[order[channel]];
                        to[channel] = path.active ? path.panTarget[order[channel]] : 0.0f;
                    }
                } else {
                    for (std::uint32_t channel = 0; channel < renderChannels; ++channel) {
                        from[channel] = path.ambApplied[channel];
                        to[channel] = path.active ? path.ambTarget[channel] : 0.0f;
                    }
                }
                const bool fromZero = !hasNonZero(from);
                const bool toZero = !hasNonZero(to);
                if (!useAttr11 && fromZero && toZero && !path.active) {
                    continue;
                }
                if (path.pendingResponse) {
                    path.response = std::move(*path.pendingResponse);
                    path.pendingResponse.reset();
                }
                const auto& response = path.response;
                Dsp::producePathSamples(source.history, start, frame, response.delay, response.filtered, response.absorption, response.filterSpectrum.get(), scratch, scratch.samples.data());
                if ((configuration.flags & 16u) != 0) {
                    Dsp::applyPathFilter(path.pathFilter, scratch.samples.data(), frame);
                }
                if (!fromZero || !toZero) {
                    Dsp::mixPathSamples(scratch.samples.data(), frame, renderChannels, from.data(), to.data(), interleaved, scratch.mix.data());
                }
                if (useAttr11) {
                    path.attrOld = path.attrNew;
                }
                path.ambApplied = path.ambTarget;
                path.panApplied = path.panTarget;
                path.weightApplied = path.weightTarget;
            }
            {
                const int savedErrno = errno;
                const bool written = GuestCopyOut_nid_no_patch(info.output, scratch.mix.data(), mixBytes);
                errno = savedErrno;
                require(written, __func__);
            }
        }
        std::uint32_t finalChannels = 0;
        if ((info.format == 8 || info.format == 9) && (configuration.flags & 8u) != 0) finalChannels = info.channelCount;
        if (!copyGuestOut(&(infos + index)->channelCount, finalChannels)) return ErrorNullPointer;
    }
    return 0;
}

int APS5_VABI sceAudioPropagationReportApi(std::uint32_t category, AudioPropagationHandle handle, std::int32_t result, std::int32_t operation, const char* function, const char* format, ...) {
    require(category < 2, __func__);

#ifdef _WIN32
    __builtin_sysv_va_list arguments;
    __builtin_sysv_va_start(arguments, format);
#else
    std::va_list arguments;
    va_start(arguments, format);
#endif

    ReportInfo info{};
    info.size = sizeof(info);
    info.handle = handle;
    info.category = category;
    info.result = result;
    info.operation = operation;
    info.function = function;
    info.format = format;
    static_assert(sizeof(arguments) == sizeof(info.arguments));
    std::memcpy(&info.arguments, &arguments, sizeof(info.arguments));

    struct Invocation {
        ReportRegistration* registration;
        std::uint64_t generation;
        ReportHandler handler;
        void* userData;
    };
    auto& state = registry();
    std::array<Invocation, 8> invocations{};
    std::size_t invocationCount = 0;
    {
        std::lock_guard lock(state.reportMutex);
        for (auto& registration : state.reportHandlers[category]) {
            if (registration.handler) invocations[invocationCount++] = {&registration, registration.generation, registration.handler, registration.userData};
        }
    }
    for (std::size_t idx = 0; idx < invocationCount; ++idx) {
        const auto& invocation = invocations[idx];
        auto& registration = *invocation.registration;
        {
            std::lock_guard lock(state.reportMutex);
            if (registration.generation != invocation.generation || registration.handler != invocation.handler || registration.userData != invocation.userData) continue;
            ++registration.activeCalls;
        }
        ActiveReportCall activeCall(state, registration);
        ReportInfo handlerInfo = info;
        invocation.handler(&handlerInfo, invocation.userData);
    }
#ifdef _WIN32
    __builtin_sysv_va_end(arguments);
#else
    va_end(arguments);
#endif
    return 0;
}

int APS5_VABI sceAudioPropagationResetAttributes(Attribute* attributes, std::uint32_t count) {
    if (!attributes) return ErrorNullPointer;
    if (!count) return ErrorInvalidArgument;
    constexpr std::uint32_t kStackAttrs = 64;
    std::array<Attribute, kStackAttrs> stackAttrs{};
    std::vector<Attribute> heapAttrs;
    const auto address = reinterpret_cast<std::uintptr_t>(attributes);
    const std::size_t maxByAddr = (UINTPTR_MAX - address) / sizeof(Attribute);
    auto readOne = [&](std::uint32_t index, Attribute& dst) {
        if (index > maxByAddr) return false;
        const int savedErrno = errno;
        const bool copied = GuestCopyIn_nid_no_patch(&dst, reinterpret_cast<const void*>(address + static_cast<std::size_t>(index) * sizeof(Attribute)), sizeof(Attribute));
        errno = savedErrno;
        return copied;
    };
    auto& state = registry();
    std::lock_guard lock(state.mutex);
    auto validateAttribute = [&](const Attribute& attribute) -> int {
        if (!attribute.value) return ErrorNullPointer;
        if (attribute.id > 0x10000) {
            const bool handle = attribute.id == 0x10001 || attribute.id == 0x20000;
            if (!handle && attribute.id - 0x10002 >= 4) return ErrorInvalidArgument;
            if (attribute.valueSize != (attribute.id == 0x20000 ? 8 : 16)) return ErrorInvalidArgument;
            if (handle) {
                const std::size_t roomCount = attribute.id == 0x10001 ? 2 : 1;
                std::array<AudioPropagationHandle, 2> rooms{};
                const int savedErrno = errno;
                const bool copied = GuestCopyIn_nid_no_patch(rooms.data(), attribute.value, roomCount * sizeof(AudioPropagationHandle));
                errno = savedErrno;
                if (!copied) return ErrorInvalidArgument;
                for (std::size_t slot = 0; slot < roomCount; ++slot) {
                    const auto room = rooms[slot];
                    if (attribute.id == 0x20000 && room == 0) continue;
                    const auto found = state.objects.find(room);
                    if (found == state.objects.end() || found->second.kind != Kind::Room || !liveSystem(state, found->second.system)) return ErrorInvalidHandle;
                }
            }
        } else if (attribute.id <= 7) {
            constexpr std::array<std::size_t, 8> sizes{16, 16, 16, 16, 24, 8, 16, 8};
            if (attribute.valueSize != sizes[attribute.id]) return ErrorInvalidArgument;
        } else if (attribute.id == 10) {
            if (attribute.valueSize != 0x6d0) return ErrorInvalidArgument;
        } else if (attribute.id != 0x10000 || attribute.valueSize != 16) {
            return ErrorInvalidArgument;
        }
        return 0;
    };
    const Attribute* attrBuf = nullptr;
    if (count <= kStackAttrs) {
        bool preloaded = false;
        if (static_cast<std::size_t>(count) <= maxByAddr) {
            const int savedErrno = errno;
            preloaded = GuestCopyIn_nid_no_patch(stackAttrs.data(), attributes, static_cast<std::size_t>(count) * sizeof(Attribute));
            errno = savedErrno;
        }
        if (!preloaded) {
            for (std::uint32_t i = 0; i < count; ++i) {
                if (!readOne(i, stackAttrs[i])) return ErrorInvalidArgument;
            }
        }
        for (std::uint32_t i = 0; i < count; ++i) {
            if (const int err = validateAttribute(stackAttrs[i])) return err;
        }
        attrBuf = stackAttrs.data();
    } else {
        constexpr std::uint32_t Chunk = 2048;
        for (std::uint32_t done = 0; done < count;) {
            const std::uint32_t step = std::min(Chunk, count - done);
            heapAttrs.resize(done + step);
            bool chunkOk = false;
            if (static_cast<std::size_t>(done + step) <= maxByAddr + 1 && static_cast<std::size_t>(step) <= (UINTPTR_MAX - (address + static_cast<std::size_t>(done) * sizeof(Attribute))) / sizeof(Attribute) + 1) {
                const int savedErrno = errno;
                chunkOk = GuestCopyIn_nid_no_patch(heapAttrs.data() + done, attributes + done, static_cast<std::size_t>(step) * sizeof(Attribute));
                errno = savedErrno;
            }
            if (!chunkOk) {
                for (std::uint32_t i = done; i < done + step; ++i) {
                    if (!readOne(i, heapAttrs[i])) return ErrorInvalidArgument;
                }
            }
            for (std::uint32_t i = done; i < done + step; ++i) {
                if (const int err = validateAttribute(heapAttrs[i])) return err;
            }
            done += step;
        }
        attrBuf = heapAttrs.data();
    }
    for (std::uint32_t index = 0; index < count; ++index) {
        const Attribute& attribute = attrBuf[index];
        if (attribute.id == 10) {
            std::array<std::uint8_t, 0x6d0> reset{};
            std::uint32_t descriptorId = 0x010107da;
            std::uint64_t descriptorSize = 0x6d0;
            std::memcpy(reset.data(), &descriptorId, sizeof(descriptorId));
            std::memcpy(reset.data() + 8, &descriptorSize, sizeof(descriptorSize));
            const float one = 1.0f;
            for (std::uint32_t entry = 0; entry < 36; ++entry) {
                const std::size_t base = 0x10 + static_cast<std::size_t>(entry) * 0x30;
                std::memcpy(reset.data() + base + 0x08, &one, sizeof(one));
                std::memcpy(reset.data() + base + 0x14, &one, sizeof(one));
            }
            const int savedErrno = errno;
            const bool copied = GuestCopyOut_nid_no_patch(const_cast<void*>(attribute.value), reset.data(), reset.size());
            errno = savedErrno;
            if (!copied) return ErrorNullPointer;
            continue;
        }
        std::array<std::uint32_t, 4> value{};
        std::size_t bytes = 0;
        switch (attribute.id) {
            case 0: bytes = 12; break;
            case 1: value[2] = 0x3f800000; bytes = 12; break;
            case 2: value = {3, 0x42c80000, 0x3f800000, 0x3f800000}; bytes = 16; break;
            case 3: value = {0x3f800000, 0x41f00000, 0x3f333333, 0x43870000}; bytes = 16; break;
            case 4: bytes = 16; break;
            case 5: bytes = 4; break;
            case 6:
            case 7: bytes = 8; break;
            case 0x10001: bytes = 16; break;
            case 0x10002: value = {0x3f000000, 0x3f000000, 0x3f000000, 0}; bytes = 12; break;
            case 0x10003: value[2] = 0x3f800000; bytes = 12; break;
            case 0x10004: value[1] = 0x3f800000; bytes = 12; break;
            default: return ErrorInvalidArgument;
        }
        const int savedErrno = errno;
        const bool copied = GuestCopyOut_nid_no_patch(const_cast<void*>(attribute.value), value.data(), bytes);
        errno = savedErrno;
        if (!copied) return ErrorNullPointer;
    }
    return 0;
}

int APS5_VABI sceAudioPropagationSourceQueryInfo(AudioPropagationHandle source, SourceInfo* info) {
    auto& state = registry();
    std::lock_guard lock(state.mutex);
    const auto found = state.objects.find(source);
    if (found == state.objects.end() || found->second.kind != Kind::Source || !liveSystem(state, found->second.system)) return ErrorInvalidHandle;
    if (!info) return ErrorNullPointer;
    const SourceInfo local = state.sources.at(source).info;
    return copyGuestOut(info, local) ? 0 : ErrorNullPointer;
}

int APS5_VABI sceAudioPropagationSystemLock(AudioPropagationHandle system) {
    auto& state = registry();
    std::shared_ptr<SystemLockState> systemLock;
    {
        std::lock_guard lock(state.mutex);
        const auto found = state.systemLocks.find(system);
        if (found == state.systemLocks.end() || !liveSystem(state, system)) return ErrorInvalidHandle;
        systemLock = found->second;
    }
    std::unique_lock lock(systemLock->mutex);
    const auto currentThread = std::this_thread::get_id();
    systemLock->changed.wait(lock, [&] { return systemLock->destroying || systemLock->depth == 0 || systemLock->owner == currentThread; });
    if (systemLock->destroying) return ErrorInvalidHandle;
    systemLock->owner = currentThread;
    ++systemLock->depth;
    return 0;
}

int APS5_VABI sceAudioPropagationSystemQueryInfo(AudioPropagationHandle system, SystemInfo* info, std::size_t size) {
    auto& state = registry();
    std::lock_guard lock(state.mutex);
    if (!liveSystem(state, system) || !info || size != sizeof(SystemInfo)) return ErrorInvalidHandle;
    SystemState configuration{};
    if (!readSystemState(system, configuration) || configuration.magic != SystemMagic) return ErrorInvalidHandle;
    SystemInfo localInfo{};
    const int savedErrno = errno;
    const bool read = GuestCopyIn_nid_no_patch(&localInfo, info, sizeof(localInfo));
    errno = savedErrno;
    if (!read) return ErrorInvalidHandle;
    localInfo.cpuMemory = configuration.cpuMemory;
    localInfo.cpuMemorySize = configuration.cpuMemorySize;
    localInfo.index = configuration.index;
    localInfo.frameSamples = configuration.frameSamples;
    localInfo.parameter24 = 1;
    localInfo.maxSources = configuration.maxSources;
    localInfo.maxMaterials = configuration.maxMaterials;
    localInfo.pathCapacityPerSource = configuration.pathCapacityPerSource;
    localInfo.propagationSpeed = configuration.propagationSpeed;
    const bool copied = GuestCopyOut_nid_no_patch(info, &localInfo, sizeof(localInfo));
    errno = savedErrno;
    if (!copied) return ErrorInvalidHandle;
    return 0;
}

std::int32_t APS5_VABI sceAudioPropagationMaterialQueryInfo(AudioPropagationHandle material, MaterialInfo* info) {
    auto& state = registry();
    std::lock_guard lock(state.mutex);
    const auto found = state.objects.find(material);
    if (found == state.objects.end() || found->second.kind != Kind::Material || !liveSystem(state, found->second.system)) return ErrorInvalidHandle;
    if (!info) return ErrorNullPointer;
    const auto& stored = state.materials.at(material);
    MaterialInfo local{};
    local.system = found->second.system;
    local.id = MaterialId;
    local.size = MaterialSize;
    local.opaque = stored.opaque;
    local.parameters = stored.parameters;
    local.index = stored.index;
    return copyGuestOutBytes(info, &local, MaterialInfoWireSize) ? 0 : ErrorNullPointer;
}

std::int32_t APS5_VABI sceAudioPropagationAudioPathQueryInfo(AudioPropagationHandle path, AudioPathInfo* info) {
    auto& state = registry();
    std::lock_guard lock(state.mutex);
    const auto found = state.objects.find(path);
    if (found == state.objects.end() || found->second.kind != Kind::Path || !liveSystem(state, found->second.system)) return ErrorInvalidHandle;
    if (!info) return ErrorNullPointer;
    const auto& sourceState = state.sources.at(found->second.parentSource);
    const auto& stored = sourceState.paths[found->second.pathSlot];
    const auto& pathData = stored.data;
    AudioPathInfo header{};
    header.system = found->second.system;
    header.index = found->second.pathSlot;
    header.pointCount = pathData.pointCount;
    header.flags = pathData.flags;
    float gain = stored.gain;
    for (std::uint32_t index = 0; index < pathData.pointCount && index < MaxPathPoints; ++index) {
        gain *= pathData.points[index].gain;
    }
    header.gain = gain;
    float length = 0.0f;
    for (std::uint32_t index = 1; index < pathData.pointCount && index < MaxPathPoints; ++index) {
        const auto& previous = pathData.points[index - 1].position;
        const auto& current = pathData.points[index].position;
        const float dx = current[0] - previous[0];
        const float dy = current[1] - previous[1];
        const float dz = current[2] - previous[2];
        length += std::sqrt(dx * dx + dy * dy + dz * dz);
    }
    header.attenuation = length > 0.0f ? 1.0f / length : 0.0f;
    if (!copyGuestOut(info, header)) return ErrorNullPointer;
    auto* output = reinterpret_cast<std::byte*>(info) + sizeof(AudioPathInfo);
    for (std::uint32_t index = 0; index < pathData.pointCount && index < MaxPathPoints; ++index) {
        const auto& point = pathData.points[index];
        struct Prefix {
            float position[4];
            float gain;
        };
        const Prefix prefix{{point.position[0], point.position[1], point.position[2], 0.0f}, point.gain};
        if (!copyGuestOutBytes(output + static_cast<std::size_t>(index) * sizeof(AudioPathPointInfo), &prefix, sizeof(prefix))) return ErrorNullPointer;
        const AudioPropagationHandle material = index == 1 && point.material != 0 ? point.material : DefaultMaterialHandle;
        if (!copyGuestOutBytes(output + static_cast<std::size_t>(index) * sizeof(AudioPathPointInfo) + offsetof(AudioPathPointInfo, material), &material, sizeof(material))) return ErrorNullPointer;
    }
    return 0;
}

std::int32_t APS5_VABI sceAudioPropagationPortalQueryInfo(AudioPropagationHandle portal, PortalInfo* info, std::size_t size) {
    auto& state = registry();
    std::lock_guard lock(state.mutex);
    const auto found = state.objects.find(portal);
    if (found == state.objects.end() || found->second.kind != Kind::Portal || !liveSystem(state, found->second.system)) return ErrorInvalidHandle;
    if (!info || size < sizeof(PortalInfo)) return ErrorNullPointer;
    const auto& stored = state.portalAttrs.at(portal);
    PortalInfo local{};
    local.system = found->second.system;
    local.rows = stored.rows;
    local.rooms = stored.rooms;
    return copyGuestOut(info, local) ? 0 : ErrorNullPointer;
}

int APS5_VABI sceAudioPropagationReportRegisterHandler(std::uint32_t category, ReportHandler handler, void* userData, ReportRegistration** registration) {
    if (category >= 2) return -4;
    if (!handler) return -2;
    auto& state = registry();
    std::lock_guard lock(state.reportMutex);
    for (auto& slot : state.reportHandlers[category]) {
        if (!slot.handler && slot.activeCalls == 0) {
            slot.userData = userData;
            slot.handler = handler;
            ++slot.generation;
            if (registration) {
                if (!copyGuestOut(registration, &slot)) {
                    slot.userData = nullptr;
                    slot.handler = nullptr;
                    --slot.generation;
                    return -1;
                }
            }
            return 0;
        }
    }
    return -3;
}

int APS5_VABI sceAudioPropagationReportUnregisterHandler(ReportRegistration* registration) {
    if (!registration) return -1;
    auto& state = registry();
    std::unique_lock lock(state.reportMutex);
    for (auto& category : state.reportHandlers) {
        for (auto& slot : category) {
            if (&slot == registration && slot.handler) {
                slot.handler = nullptr;
                slot.userData = nullptr;
                const auto activeHere = static_cast<std::size_t>(std::count(activeReportCallbacks().begin(), activeReportCallbacks().end(), &slot));
                state.reportChanged.wait(lock, [&] { return slot.activeCalls <= activeHere; });
                return 0;
            }
        }
    }
    return -1;
}

int APS5_VABI sceAudioPropagationSystemEnumHandles(AudioPropagationHandle* handles, std::uint32_t capacity) {
    if (!handles && capacity != 0) return ErrorInvalidArgument;
    auto& state = registry();
    std::lock_guard lock(state.mutex);
    const auto total = static_cast<std::uint32_t>(state.systemOrder.size());
    if (handles) {
        const auto copied = std::min(capacity, total);
        for (std::uint32_t index = 0; index < copied; ++index) {
            if (!copyGuestOut(handles + index, state.systemOrder[state.systemOrder.size() - index - 1])) return ErrorNullPointer;
        }
    }
    return static_cast<int>(total);
}

int APS5_VABI sceAudioPropagationSystemUnlock(AudioPropagationHandle system) {
    auto& state = registry();
    std::shared_ptr<SystemLockState> systemLock;
    {
        std::lock_guard lock(state.mutex);
        const auto found = state.systemLocks.find(system);
        if (found == state.systemLocks.end() || !liveSystem(state, system)) return ErrorInvalidHandle;
        systemLock = found->second;
    }
    {
        std::lock_guard lock(systemLock->mutex);
        if (systemLock->owner != std::this_thread::get_id() || systemLock->depth == 0) return ErrorInvalidArgument;
        if (--systemLock->depth == 0) {
            systemLock->owner = std::thread::id{};
            systemLock->changed.notify_all();
        }
    }
    return 0;
}


int APS5_VABI libSceAudioPropagationUnknown_fOTrQvqzABM_nid_no_patch(AudioPropagationHandle system, AudioPropagationHandle* handles, std::size_t size) {
    auto& state = registry();
    std::lock_guard lock(state.mutex);
    if (!liveSystem(state, system) || !handles) return ErrorInvalidHandle;
    const auto& slots = state.systemSourceSlots[system];
    const std::size_t writable = size / sizeof(AudioPropagationHandle);
    std::size_t count = 0;
    for (const auto handle : slots) {
        if (handle == 0) continue;
        if (count < writable && !copyGuestOut(handles + count, handle)) return ErrorNullPointer;
        ++count;
    }
    return static_cast<int>(count);
}

APS5_EXPORT("fOTrQvqzABM", libSceAudioPropagationUnknown_fOTrQvqzABM_nid_no_patch);

int APS5_VABI libSceAudioPropagationUnknown_TrQMW7ARZXY_nid_no_patch(AudioPropagationHandle system, AudioPropagationHandle* handles, std::size_t size) {
    auto& state = registry();
    std::lock_guard lock(state.mutex);
    if (!liveSystem(state, system) || !handles) return ErrorInvalidHandle;
    const auto& slots = state.systemMaterialSlots[system];
    const std::size_t writable = size / sizeof(AudioPropagationHandle);
    std::size_t count = 0;
    for (const auto handle : slots) {
        if (handle == 0) continue;
        if (count < writable && !copyGuestOut(handles + count, handle)) return ErrorNullPointer;
        ++count;
    }
    return static_cast<int>(count);
}

APS5_EXPORT("TrQMW7ARZXY", libSceAudioPropagationUnknown_TrQMW7ARZXY_nid_no_patch);

int APS5_VABI libSceAudioPropagationUnknown_mdH4mANi9GI_nid_no_patch(AudioPropagationHandle system, AudioPropagationHandle* handles, std::uint32_t capacity) {
    auto& state = registry();
    std::lock_guard lock(state.mutex);
    if (!liveSystem(state, system)) return ErrorInvalidHandle;
    const auto& slots = state.systemPortalSlots[system];
    std::uint32_t count = 0;
    for (const auto handle : slots) {
        if (handle == 0) continue;
        if (handles && count < capacity && !copyGuestOut(handles + count, handle)) return ErrorNullPointer;
        ++count;
    }
    return static_cast<int>(count);
}

APS5_EXPORT("mdH4mANi9GI", libSceAudioPropagationUnknown_mdH4mANi9GI_nid_no_patch);

int APS5_VABI libSceAudioPropagationUnknown_o0gGIp1vd6A_nid_no_patch(AudioPropagationHandle system, AudioPropagationHandle* handles, std::uint32_t capacity) {
    auto& state = registry();
    std::lock_guard lock(state.mutex);
    if (!liveSystem(state, system)) return ErrorInvalidHandle;
    const auto& slots = state.systemRoomSlots[system];
    std::uint32_t count = 0;
    for (const auto handle : slots) {
        if (handle == 0) continue;
        if (handles && count < capacity && !copyGuestOut(handles + count, handle)) return ErrorNullPointer;
        ++count;
    }
    return static_cast<int>(count);
}

APS5_EXPORT("o0gGIp1vd6A", libSceAudioPropagationUnknown_o0gGIp1vd6A_nid_no_patch);

}
