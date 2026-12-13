#include "prx/libSceNpUniversalDataSystem/include/Api.hpp"
#include "prx/libSceNpUniversalDataSystem/src/NpUniversalDataSystem.hpp"
#include "SceTypes.hpp"
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <stdexcept>
#include <atomic>
#include <thread>
#include <vector>

static void Require(bool value, int line) {
    if (value) return;
    std::fprintf(stderr, "UDS query check failed at line %d\n", line);
    std::abort();
}
#define CHECK(value) Require((value), __LINE__)

template <typename Call>
static bool RejectsArgument(Call&& call) {
    try {
        call();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

namespace {

struct EventPropertyCheckpointState {
    std::mutex mutex;
    std::condition_variable changed;
    std::thread::id validator;
    std::thread::id appender;
    std::thread::id traversalLockOwner;
    std::thread::id mutationLockOwner;
    bool traversalActive = false;
    bool appenderRegistered = false;
    bool mutationEntered = false;
    bool probeDone = false;
    bool mutationHeldLock = false;
    bool overlap = false;
    bool stop = false;
    int traversals = 0;
};

EventPropertyCheckpointState checkpointState;

void ObserveEventPropertyCheckpoint(Uds::EventPropertyCheckpoint checkpoint, std::thread::id lockOwner) {
    std::unique_lock lock(checkpointState.mutex);
    switch (checkpoint) {
    case Uds::EventPropertyCheckpoint::TraversalBegin:
        if (std::this_thread::get_id() != checkpointState.validator) return;
        CHECK(lockOwner == std::this_thread::get_id());
        checkpointState.traversalLockOwner = lockOwner;
        checkpointState.traversalActive = true;
        ++checkpointState.traversals;
        if (checkpointState.mutationEntered) {
            checkpointState.overlap = true;
            checkpointState.stop = true;
        }
        checkpointState.changed.notify_all();
        return;
    case Uds::EventPropertyCheckpoint::TraversalEnd:
        if (std::this_thread::get_id() != checkpointState.validator) return;
        CHECK(lockOwner == std::this_thread::get_id());
        checkpointState.traversalActive = false;
        checkpointState.changed.notify_all();
        return;
    case Uds::EventPropertyCheckpoint::MutationBegin:
        if (std::this_thread::get_id() != checkpointState.appender) return;
        CHECK(lockOwner == std::this_thread::get_id());
        checkpointState.mutationLockOwner = lockOwner;
        checkpointState.mutationEntered = true;
        if (checkpointState.traversalActive) {
            checkpointState.overlap = true;
            checkpointState.stop = true;
        }
        checkpointState.changed.notify_all();
        const bool probed = checkpointState.changed.wait_for(lock, std::chrono::seconds(10), [] {
            return checkpointState.probeDone;
        });
        CHECK(probed);
        checkpointState.mutationEntered = false;
        checkpointState.changed.notify_all();
        return;
    }
}

}

template <typename Stat>
static bool Zeroed(const Stat& stat) {
    const auto* bytes = reinterpret_cast<const unsigned char*>(&stat);
    for (std::size_t index = 0; index < sizeof(stat); ++index) {
        if (bytes[index] != 0) return false;
    }
    return true;
}

static bool EventCallsNotInitialized() {
    constexpr int notInitialized = static_cast<int>(0x80553117u);
    NpUniversalDataSystemEvent* event = nullptr;
    NpUniversalDataSystemEventPropertyObject* object = nullptr;
    NpUniversalDataSystemEventPropertyArray* array = nullptr;
    std::size_t size = 0;
    const int results[] = {
        sceNpUniversalDataSystemCreateEvent("Event", nullptr, &event, nullptr),
        sceNpUniversalDataSystemCreateEvent(nullptr, nullptr, nullptr, nullptr),
        sceNpUniversalDataSystemDestroyEvent(nullptr),
        sceNpUniversalDataSystemEventEstimateSize(nullptr, &size),
        sceNpUniversalDataSystemEventToString(nullptr, nullptr, 0, nullptr),
        sceNpUniversalDataSystemCreateEventPropertyObject(&object),
        sceNpUniversalDataSystemCreateEventPropertyObject(nullptr),
        sceNpUniversalDataSystemDestroyEventPropertyObject(nullptr),
        sceNpUniversalDataSystemEventPropertyObjectSetString(nullptr, nullptr, nullptr),
        sceNpUniversalDataSystemEventPropertyObjectSetInt32(nullptr, nullptr, 1),
        sceNpUniversalDataSystemEventPropertyObjectSetUInt32(nullptr, nullptr, 1),
        sceNpUniversalDataSystemEventPropertyObjectSetInt64(nullptr, nullptr, 1),
        sceNpUniversalDataSystemEventPropertyObjectSetUInt64(nullptr, nullptr, 1),
        sceNpUniversalDataSystemEventPropertyObjectSetFloat32(nullptr, nullptr, 1.0f),
        sceNpUniversalDataSystemEventPropertyObjectSetFloat64(nullptr, nullptr, 1.0),
        sceNpUniversalDataSystemEventPropertyObjectSetBool(nullptr, nullptr, true),
        sceNpUniversalDataSystemEventPropertyObjectSetBinary(nullptr, nullptr, nullptr, 0),
        sceNpUniversalDataSystemEventPropertyObjectSetObject(nullptr, nullptr, nullptr, nullptr),
        sceNpUniversalDataSystemEventPropertyObjectSetArray(nullptr, nullptr, nullptr, nullptr),
        sceNpUniversalDataSystemCreateEventPropertyArray(&array),
        sceNpUniversalDataSystemCreateEventPropertyArray(nullptr),
        sceNpUniversalDataSystemDestroyEventPropertyArray(nullptr),
        sceNpUniversalDataSystemEventPropertyArraySetString(nullptr, nullptr),
        sceNpUniversalDataSystemEventPropertyArraySetInt32(nullptr, 1),
        sceNpUniversalDataSystemEventPropertyArraySetUInt32(nullptr, 1),
        sceNpUniversalDataSystemEventPropertyArraySetInt64(nullptr, 1),
        sceNpUniversalDataSystemEventPropertyArraySetUInt64(nullptr, 1),
        sceNpUniversalDataSystemEventPropertyArraySetFloat32(nullptr, 1.0f),
        sceNpUniversalDataSystemEventPropertyArraySetFloat64(nullptr, 1.0),
        sceNpUniversalDataSystemEventPropertyArraySetBool(nullptr, true),
        sceNpUniversalDataSystemEventPropertyArraySetBinary(nullptr, nullptr, 0),
        sceNpUniversalDataSystemEventPropertyArraySetObject(nullptr, nullptr, nullptr),
        sceNpUniversalDataSystemEventPropertyArraySetArray(nullptr, nullptr, nullptr),
    };
    bool rejected = true;
    for (std::size_t index = 0; index < sizeof(results) / sizeof(results[0]); ++index) {
        if (results[index] == notInitialized) continue;
        std::fprintf(stderr, "UDS call %zu returned 0x%08X before Initialize\n", index, static_cast<unsigned>(results[index]));
        rejected = false;
    }
    if (!rejected) return false;
    return event == nullptr && object == nullptr && array == nullptr && size == 0;
}

static void TestUdsGuestPointers() {
    constexpr int invalidArgument = static_cast<int>(0x80553102u);
    constexpr int invalidEventName = static_cast<int>(0x8055310Du);

    errno = 71;
    CHECK(sceNpUniversalDataSystemInitialize(reinterpret_cast<const NpUniversalDataSystemInitParam*>(std::uintptr_t{0x10})) == invalidArgument);
    CHECK(errno == 71);

    const NpUniversalDataSystemInitParam initParam{sizeof(NpUniversalDataSystemInitParam), 1024};
    CHECK(sceNpUniversalDataSystemInitialize(&initParam) == 0);

    errno = 71;
    CHECK(sceNpUniversalDataSystemGetMemoryStat(reinterpret_cast<NpUniversalDataSystemMemoryStat*>(std::uintptr_t{0x10})) == invalidArgument);
    CHECK(errno == 71);

    errno = 71;
    CHECK(sceNpUniversalDataSystemGetStorageStat(1, reinterpret_cast<NpUniversalDataSystemStorageStat*>(std::uintptr_t{0x10})) == invalidArgument);
    CHECK(errno == 71);

    errno = 71;
    CHECK(sceNpUniversalDataSystemCreateHandle(reinterpret_cast<int*>(std::uintptr_t{0x10})) == invalidArgument);
    CHECK(errno == 71);

    int id1 = 0;
    CHECK(sceNpUniversalDataSystemCreateContext(&id1, 1, 0, 0) == 0);
    errno = 71;
    CHECK(sceNpUniversalDataSystemCreateContext(reinterpret_cast<int*>(std::uintptr_t{0x10}), 1, 0, 0) == invalidArgument);
    CHECK(errno == 71);
    int id2 = 0;
    CHECK(sceNpUniversalDataSystemCreateContext(&id2, 1, 0, 0) == 0 && id2 == id1 + 1);

    errno = 71;
    auto* const sentinelEvent = reinterpret_cast<NpUniversalDataSystemEvent*>(std::uintptr_t{0x1234});
    NpUniversalDataSystemEvent* eventOut = sentinelEvent;
    CHECK(sceNpUniversalDataSystemCreateEvent(reinterpret_cast<const char*>(std::uintptr_t{0x10}), nullptr, &eventOut, nullptr) == invalidEventName);
    CHECK(errno == 71 && eventOut == sentinelEvent);

    errno = 71;
    CHECK(sceNpUniversalDataSystemCreateEvent("test_event", nullptr, &eventOut, reinterpret_cast<NpUniversalDataSystemEventPropertyObject**>(std::uintptr_t{0x10})) == invalidArgument);
    CHECK(errno == 71 && eventOut == sentinelEvent);

    NpUniversalDataSystemEvent* createdEvent = nullptr;
    CHECK(sceNpUniversalDataSystemCreateEvent("test_event", nullptr, &createdEvent, nullptr) == 0 && createdEvent != nullptr);

    char buf[64] = "sentinel_buffer";
    errno = 71;
    CHECK(sceNpUniversalDataSystemEventToString(createdEvent, buf, sizeof(buf), reinterpret_cast<std::size_t*>(std::uintptr_t{0x10})) == invalidArgument);
    CHECK(errno == 71 && std::strcmp(buf, "sentinel_buffer") == 0);

    std::size_t outSize = 999;
    errno = 71;
    CHECK(sceNpUniversalDataSystemEventToString(createdEvent, reinterpret_cast<char*>(std::uintptr_t{0x10}), sizeof(buf), &outSize) == invalidArgument);
    CHECK(errno == 71 && outSize == 999);

    CHECK(sceNpUniversalDataSystemDestroyEvent(createdEvent) == 0);
    CHECK(sceNpUniversalDataSystemDestroyContext(id1) == 0 && sceNpUniversalDataSystemDestroyContext(id2) == 0);
    CHECK(sceNpUniversalDataSystemTerminate() == 0);
}

int main() {
    constexpr int invalidArgument = static_cast<int>(0x80553102u);
    constexpr int invalidParamSize = static_cast<int>(0x80553112u);
    constexpr int nullEvent = static_cast<int>(0x80553116u);
    constexpr int alreadyInitialized = static_cast<int>(0x80553118u);
    CHECK(EventCallsNotInitialized());
    CHECK(sceNpUniversalDataSystemInitialize(nullptr) == invalidArgument);
    errno = EBUSY;
    CHECK(sceNpUniversalDataSystemInitialize(reinterpret_cast<const NpUniversalDataSystemInitParam*>(std::uintptr_t{0x10})) == invalidArgument);
    CHECK(errno == EBUSY);
    const NpUniversalDataSystemInitParam init{sizeof(NpUniversalDataSystemInitParam), 0x10000};
    for (const std::size_t size : {std::size_t{0}, std::size_t{8}, std::size_t{0xf}, std::size_t{0x11}, std::size_t{0x18},
                                   std::size_t{0x20}, std::size_t{0x100}, ~std::size_t{0}}) {
        const NpUniversalDataSystemInitParam wrongSize{size, 0x10000};
        CHECK(sceNpUniversalDataSystemInitialize(&wrongSize) == invalidParamSize);
    }
    const NpUniversalDataSystemInitParam emptyPool{sizeof(NpUniversalDataSystemInitParam), 0};
    CHECK(sceNpUniversalDataSystemInitialize(&emptyPool) == invalidArgument);
    const NpUniversalDataSystemInitParam wrongSizeEmptyPool{0x18, 0};
    CHECK(sceNpUniversalDataSystemInitialize(&wrongSizeEmptyPool) == invalidParamSize);
    CHECK(sceNpUniversalDataSystemInitialize(&init) == 0);
    const NpUniversalDataSystemInitParam wrongSize{0x18, 0x10000};
    CHECK(sceNpUniversalDataSystemInitialize(&init) == alreadyInitialized);
    CHECK(sceNpUniversalDataSystemInitialize(&wrongSize) == alreadyInitialized);
    CHECK(sceNpUniversalDataSystemInitialize(nullptr) == alreadyInitialized);

    NpUniversalDataSystemMemoryStat memory;
    std::memset(&memory, 0x5a, sizeof(memory));
    CHECK(RejectsArgument([] { sceNpUniversalDataSystemGetMemoryStat(nullptr); }));
    errno = EBUSY;
    CHECK(sceNpUniversalDataSystemGetMemoryStat(reinterpret_cast<NpUniversalDataSystemMemoryStat*>(std::uintptr_t{0x10})) == invalidArgument);
    CHECK(errno == EBUSY);
    CHECK(sceNpUniversalDataSystemGetMemoryStat(&memory) == 0 && Zeroed(memory));
    NpUniversalDataSystemStorageStat storage;
    std::memset(&storage, 0x5a, sizeof(storage));
    CHECK(RejectsArgument([] { sceNpUniversalDataSystemGetStorageStat(1, nullptr); }));
    errno = EBUSY;
    CHECK(sceNpUniversalDataSystemGetStorageStat(1, reinterpret_cast<NpUniversalDataSystemStorageStat*>(std::uintptr_t{0x10})) == invalidArgument);
    CHECK(errno == EBUSY);
    CHECK(sceNpUniversalDataSystemGetStorageStat(1, &storage) == 0 && Zeroed(storage));

    int context = -1;
    CHECK(sceNpUniversalDataSystemCreateContext(&context, 1, 0, 0) == 0 && context != -1);
    errno = EBUSY;
    CHECK(sceNpUniversalDataSystemCreateContext(reinterpret_cast<int*>(std::uintptr_t{0x10}), 1, 0, 0) == invalidArgument);
    CHECK(errno == EBUSY);
    CHECK(sceNpUniversalDataSystemDestroyContext(context) == 0);

    NpUniversalDataSystemEvent* event = nullptr;
    errno = EBUSY;
    CHECK(sceNpUniversalDataSystemCreateEvent(reinterpret_cast<const char*>(std::uintptr_t{0x10}), nullptr, &event, nullptr) ==
          static_cast<int>(0x8055310Du));
    CHECK(event == nullptr && errno == EBUSY);
    CHECK(sceNpUniversalDataSystemCreateEvent("QueryEvent", nullptr, &event, nullptr) == 0 && event != nullptr);
    errno = EBUSY;
    CHECK(sceNpUniversalDataSystemCreateEvent("QueryEvent", nullptr, reinterpret_cast<NpUniversalDataSystemEvent**>(std::uintptr_t{0x10}), nullptr) == invalidArgument);
    CHECK(errno == EBUSY);
    NpUniversalDataSystemEvent* leaked = nullptr;
    errno = EBUSY;
    CHECK(sceNpUniversalDataSystemCreateEvent("QueryEvent", nullptr, &leaked, reinterpret_cast<NpUniversalDataSystemEventPropertyObject**>(std::uintptr_t{0x10})) == invalidArgument);
    CHECK(errno == EBUSY);
    std::size_t size = 0;
    CHECK(sceNpUniversalDataSystemEventEstimateSize(nullptr, &size) == nullEvent);
    CHECK(sceNpUniversalDataSystemEventEstimateSize(reinterpret_cast<const NpUniversalDataSystemEvent*>(std::uintptr_t{0x10}), &size) == nullEvent);
    CHECK(sceNpUniversalDataSystemEventEstimateSize(event, nullptr) == static_cast<int>(0x80553102u));
    size = 0x1234;
    errno = EBUSY;
    CHECK(sceNpUniversalDataSystemEventEstimateSize(event, reinterpret_cast<std::size_t*>(std::uintptr_t{0x10})) == invalidArgument);
    CHECK(size == 0x1234 && errno == EBUSY);
    CHECK(sceNpUniversalDataSystemEventEstimateSize(event, &size) == 0 && size == 34);

    char text[8];
    std::memset(text, 'x', sizeof(text));
    std::size_t length = 0;
    CHECK(sceNpUniversalDataSystemEventToString(nullptr, text, sizeof(text), &length) == nullEvent);
    CHECK(text[0] == 'x' && length == 0);
    CHECK(sceNpUniversalDataSystemEventToString(reinterpret_cast<const NpUniversalDataSystemEvent*>(std::uintptr_t{0x10}), text, sizeof(text), &length) == nullEvent);
    CHECK(text[0] == 'x' && length == 0);
    errno = EBUSY;
    CHECK(sceNpUniversalDataSystemEventToString(event, reinterpret_cast<char*>(std::uintptr_t{0x10}), 4, &length) == invalidArgument);
    CHECK(length == 0 && errno == EBUSY);
    length = 0x1234;
    errno = EBUSY;
    CHECK(sceNpUniversalDataSystemEventToString(event, nullptr, 0, reinterpret_cast<std::size_t*>(std::uintptr_t{0x10})) == invalidArgument);
    CHECK(length == 0x1234 && errno == EBUSY);
    CHECK(sceNpUniversalDataSystemEventToString(event, text, sizeof(text), &length) == 0 && length == 61 && std::strcmp(text, "{\n    \"") == 0);
    length = 0;
    CHECK(sceNpUniversalDataSystemEventToString(event, nullptr, 0, &length) == 0 && length == 61);
    char tiny[2] = {'x', 'x'};
    CHECK(sceNpUniversalDataSystemEventToString(event, tiny, sizeof(tiny), nullptr) == 0 && tiny[0] == '{' && tiny[1] == '\0');
    CHECK(sceNpUniversalDataSystemDestroyEvent(event) == 0);
    CHECK(sceNpUniversalDataSystemEventEstimateSize(event, &size) == nullEvent);

    int udsHandle = -1;
    CHECK(sceNpUniversalDataSystemCreateHandle(&udsHandle) == 0 && udsHandle != -1);
    errno = EBUSY;
    CHECK(sceNpUniversalDataSystemCreateHandle(reinterpret_cast<int*>(std::uintptr_t{0x10})) == invalidArgument);
    CHECK(errno == EBUSY);
    CHECK(sceNpUniversalDataSystemDestroyHandle(udsHandle) == 0);
    CHECK(sceNpUniversalDataSystemAbortHandle(udsHandle) == 0);

    NpUniversalDataSystemEventPropertyArray* array = nullptr;
    CHECK(sceNpUniversalDataSystemCreateEventPropertyArray(&array) == 0 && array != nullptr);
    errno = EBUSY;
    CHECK(sceNpUniversalDataSystemCreateEventPropertyArray(reinterpret_cast<NpUniversalDataSystemEventPropertyArray**>(std::uintptr_t{0x10})) == invalidArgument);
    CHECK(errno == EBUSY);
    CHECK(sceNpUniversalDataSystemEventPropertyArraySetInt32(array, 1) == 0);
    errno = EBUSY;
    CHECK(sceNpUniversalDataSystemEventPropertyArraySetObject(array, nullptr, reinterpret_cast<NpUniversalDataSystemEventPropertyObject**>(std::uintptr_t{0x10})) == invalidArgument);
    CHECK(errno == EBUSY && array->values.size() == 1);
    errno = EBUSY;
    CHECK(sceNpUniversalDataSystemEventPropertyArraySetArray(array, nullptr, reinterpret_cast<NpUniversalDataSystemEventPropertyArray**>(std::uintptr_t{0x10})) == invalidArgument);
    CHECK(errno == EBUSY && array->values.size() == 1);
    CHECK(sceNpUniversalDataSystemDestroyEventPropertyArray(array) == 0);

    NpUniversalDataSystemEventPropertyObject* object = nullptr;
    CHECK(sceNpUniversalDataSystemCreateEventPropertyObject(&object) == 0 && object != nullptr);
    errno = EBUSY;
    CHECK(sceNpUniversalDataSystemCreateEventPropertyObject(reinterpret_cast<NpUniversalDataSystemEventPropertyObject**>(std::uintptr_t{0x10})) == invalidArgument);
    CHECK(errno == EBUSY);
    CHECK(sceNpUniversalDataSystemEventPropertyObjectSetInt32(object, "k", 1) == 0);
    errno = EBUSY;
    CHECK(sceNpUniversalDataSystemEventPropertyObjectSetObject(object, "child", nullptr, reinterpret_cast<NpUniversalDataSystemEventPropertyObject**>(std::uintptr_t{0x10})) == invalidArgument);
    CHECK(errno == EBUSY && object->properties.size() == 1);
    errno = EBUSY;
    CHECK(sceNpUniversalDataSystemEventPropertyObjectSetArray(object, "list", nullptr, reinterpret_cast<NpUniversalDataSystemEventPropertyArray**>(std::uintptr_t{0x10})) == invalidArgument);
    CHECK(errno == EBUSY && object->properties.size() == 1);
    CHECK(sceNpUniversalDataSystemDestroyEventPropertyObject(object) == 0);

    constexpr int nullObject = static_cast<int>(0x80553119u);
    constexpr int nullArray = static_cast<int>(0x8055311Au);
    auto* forgedArray = reinterpret_cast<NpUniversalDataSystemEventPropertyArray*>(std::uintptr_t{0x10});
    auto* forgedObject = reinterpret_cast<NpUniversalDataSystemEventPropertyObject*>(std::uintptr_t{0x10});
    NpUniversalDataSystemEventPropertyArray* liveArray = nullptr;
    CHECK(sceNpUniversalDataSystemCreateEventPropertyArray(&liveArray) == 0 && liveArray != nullptr);
    NpUniversalDataSystemEventPropertyObject* liveObject = nullptr;
    CHECK(sceNpUniversalDataSystemCreateEventPropertyObject(&liveObject) == 0 && liveObject != nullptr);
    CHECK(sceNpUniversalDataSystemEventPropertyArraySetInt32(nullptr, 1) == nullArray);
    CHECK(sceNpUniversalDataSystemEventPropertyObjectSetInt32(nullptr, "k", 1) == nullObject);
    CHECK(sceNpUniversalDataSystemEventPropertyArraySetInt32(forgedArray, 1) == nullArray);
    CHECK(sceNpUniversalDataSystemEventPropertyArraySetString(forgedArray, "x") == nullArray);
    CHECK(sceNpUniversalDataSystemEventPropertyObjectSetInt32(forgedObject, "k", 1) == nullObject);
    CHECK(sceNpUniversalDataSystemEventPropertyObjectSetString(forgedObject, "k", "v") == nullObject);
    CHECK(sceNpUniversalDataSystemEventPropertyArraySetObject(liveArray, forgedObject, nullptr) == nullObject);
    CHECK(sceNpUniversalDataSystemEventPropertyArraySetArray(liveArray, forgedArray, nullptr) == nullArray);
    CHECK(sceNpUniversalDataSystemEventPropertyObjectSetObject(liveObject, "k", forgedObject, nullptr) == nullObject);
    CHECK(sceNpUniversalDataSystemEventPropertyObjectSetArray(liveObject, "k", forgedArray, nullptr) == nullArray);
    CHECK(sceNpUniversalDataSystemEventPropertyArraySetInt32(reinterpret_cast<NpUniversalDataSystemEventPropertyArray*>(liveObject), 1) == nullArray);
    CHECK(sceNpUniversalDataSystemEventPropertyObjectSetInt32(reinterpret_cast<NpUniversalDataSystemEventPropertyObject*>(liveArray), "k", 1) == nullObject);
    CHECK(liveArray->values.empty() && liveObject->properties.empty());
    CHECK(sceNpUniversalDataSystemEventPropertyArraySetObject(liveArray, nullptr, nullptr) == 0);
    CHECK(sceNpUniversalDataSystemEventPropertyObjectSetObject(liveObject, "empty", nullptr, nullptr) == 0);
    CHECK(sceNpUniversalDataSystemEventPropertyArraySetInt32(liveArray, 7) == 0);
    CHECK(sceNpUniversalDataSystemEventPropertyObjectSetInt32(liveObject, "k", 7) == 0);

    NpUniversalDataSystemEventPropertyObject* sourceObject = nullptr;
    CHECK(sceNpUniversalDataSystemCreateEventPropertyObject(&sourceObject) == 0 && sourceObject != nullptr);
    CHECK(sceNpUniversalDataSystemEventPropertyObjectSetInt32(sourceObject, "c", 1) == 0);
    NpUniversalDataSystemEventPropertyObject* childObject = nullptr;
    CHECK(sceNpUniversalDataSystemEventPropertyArraySetObject(liveArray, sourceObject, &childObject) == 0 && childObject != nullptr);
    CHECK(childObject != sourceObject);
    CHECK(sceNpUniversalDataSystemEventPropertyObjectSetInt32(childObject, "c", 2) == 0);

    NpUniversalDataSystemEventPropertyArray* sourceArray = nullptr;
    CHECK(sceNpUniversalDataSystemCreateEventPropertyArray(&sourceArray) == 0 && sourceArray != nullptr);
    NpUniversalDataSystemEventPropertyArray* childArray = nullptr;
    CHECK(sceNpUniversalDataSystemEventPropertyObjectSetArray(liveObject, "list", sourceArray, &childArray) == 0 && childArray != nullptr);
    CHECK(childArray != sourceArray);
    CHECK(sceNpUniversalDataSystemEventPropertyArraySetInt32(childArray, 3) == 0);
    CHECK(sceNpUniversalDataSystemDestroyEventPropertyArray(sourceArray) == 0);
    CHECK(sceNpUniversalDataSystemEventPropertyArraySetInt32(childArray, 4) == 0);

    CHECK(sceNpUniversalDataSystemDestroyEventPropertyArray(liveArray) == 0);
    CHECK(sceNpUniversalDataSystemEventPropertyArraySetInt32(liveArray, 1) == nullArray);
    CHECK(sceNpUniversalDataSystemEventPropertyObjectSetInt32(childObject, "c", 3) == nullObject);
    CHECK(sceNpUniversalDataSystemDestroyEventPropertyObject(sourceObject) == 0);
    CHECK(sceNpUniversalDataSystemDestroyEventPropertyObject(liveObject) == 0);
    CHECK(sceNpUniversalDataSystemEventPropertyObjectSetInt32(liveObject, "k", 1) == nullObject);
    CHECK(sceNpUniversalDataSystemEventPropertyArraySetInt32(childArray, 5) == nullArray);

    constexpr std::size_t concurrentPrefill = 2000000;
    constexpr int concurrentAppends = 100;
    constexpr int concurrentValidations = 100;
    constexpr int concurrentRounds = 4;
    NpUniversalDataSystemEventPropertyObject* concurrentRoot = nullptr;
    CHECK(sceNpUniversalDataSystemCreateEventPropertyObject(&concurrentRoot) == 0 && concurrentRoot != nullptr);
    NpUniversalDataSystemEventPropertyArray* concurrentSource = nullptr;
    CHECK(sceNpUniversalDataSystemCreateEventPropertyArray(&concurrentSource) == 0 && concurrentSource != nullptr);
    NpUniversalDataSystemEventPropertyArray* concurrentNested = nullptr;
    CHECK(sceNpUniversalDataSystemEventPropertyObjectSetArray(concurrentRoot, "list", concurrentSource, &concurrentNested) == 0 && concurrentNested != nullptr);
    CHECK(sceNpUniversalDataSystemDestroyEventPropertyArray(concurrentSource) == 0);
    auto* concurrentForged = reinterpret_cast<NpUniversalDataSystemEventPropertyArray*>(std::uintptr_t{0x10});
    const std::vector<std::uint8_t> concurrentPayload(1u << 22, 0x5a);
    UdsSetEventPropertyCheckpointHook_nid_no_patch(ObserveEventPropertyCheckpoint);
    for (int round = 0; round < concurrentRounds; ++round) {
        concurrentNested->values.clear();
        concurrentNested->values.shrink_to_fit();
        concurrentNested->values.reserve(concurrentPrefill);
        for (std::size_t index = 0; index < concurrentPrefill; ++index) {
            concurrentNested->values.emplace_back(static_cast<std::int32_t>(index));
        }
        {
            std::lock_guard lock(checkpointState.mutex);
            checkpointState.validator = std::thread::id{};
            checkpointState.appender = std::thread::id{};
            checkpointState.traversalLockOwner = std::thread::id{};
            checkpointState.mutationLockOwner = std::thread::id{};
            checkpointState.traversalActive = false;
            checkpointState.appenderRegistered = false;
            checkpointState.mutationEntered = false;
            checkpointState.probeDone = false;
            checkpointState.mutationHeldLock = false;
            checkpointState.overlap = false;
            checkpointState.stop = false;
            checkpointState.traversals = 0;
        }
        std::thread appender([&] {
            {
                std::lock_guard lock(checkpointState.mutex);
                checkpointState.appender = std::this_thread::get_id();
                checkpointState.appenderRegistered = true;
                checkpointState.changed.notify_all();
            }
            CHECK(sceNpUniversalDataSystemEventPropertyArraySetBinary(concurrentNested, concurrentPayload.data(), concurrentPayload.size()) == 0);
            for (int index = 1; index < concurrentAppends; ++index) {
                sceNpUniversalDataSystemEventPropertyArraySetInt32(concurrentNested, index);
                std::lock_guard lock(checkpointState.mutex);
                if (checkpointState.stop) break;
            }
        });
        std::thread probe([&] {
            {
                std::unique_lock lock(checkpointState.mutex);
                const bool entered = checkpointState.changed.wait_for(lock, std::chrono::seconds(10), [] {
                    return checkpointState.appenderRegistered && checkpointState.mutationEntered;
                });
                CHECK(entered);
            }
            std::unique_lock<Uds::EventPropertyMutex> observed(Uds::PublicEventPropertyMutex(), std::try_to_lock);
            {
                std::lock_guard lock(checkpointState.mutex);
                checkpointState.mutationHeldLock = !observed.owns_lock();
                checkpointState.probeDone = true;
                checkpointState.changed.notify_all();
            }
            CHECK(checkpointState.mutationHeldLock);
        });
        std::thread validator([&] {
            {
                std::unique_lock lock(checkpointState.mutex);
                checkpointState.validator = std::this_thread::get_id();
                const bool probed = checkpointState.changed.wait_for(lock, std::chrono::seconds(10), [] {
                    return checkpointState.probeDone || checkpointState.stop;
                });
                CHECK(probed);
            }
            for (int index = 0; index < concurrentValidations; ++index) {
                CHECK(sceNpUniversalDataSystemEventPropertyArraySetInt32(concurrentForged, index) == nullArray);
                std::lock_guard lock(checkpointState.mutex);
                if (checkpointState.stop) break;
            }
        });
        appender.join();
        probe.join();
        validator.join();
        CHECK(checkpointState.traversals > 0);
        CHECK(checkpointState.mutationHeldLock);
        CHECK(checkpointState.mutationLockOwner == checkpointState.appender);
        CHECK(checkpointState.traversalLockOwner == checkpointState.validator);
        CHECK(!checkpointState.overlap);
        CHECK(concurrentNested->values.size() == concurrentPrefill + concurrentAppends);
    }
    UdsSetEventPropertyCheckpointHook_nid_no_patch(nullptr);
    CHECK(sceNpUniversalDataSystemDestroyEventPropertyObject(concurrentRoot) == 0);

    CHECK(sceNpUniversalDataSystemTerminate() == 0);
    CHECK(EventCallsNotInitialized());
    TestUdsGuestPointers();
    CHECK(sceNpUniversalDataSystemInitialize(&init) == 0);
    CHECK(sceNpUniversalDataSystemInitialize(&init) == alreadyInitialized);

    std::puts("UDS query tests passed");
    return 0;
}
