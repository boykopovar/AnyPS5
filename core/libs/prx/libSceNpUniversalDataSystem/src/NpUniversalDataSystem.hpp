#ifndef CORE_LIBS_PRX_LIBSCENPUNIVERSALDATASYSTEM_NPUNIVERSALDATASYSTEM_HPP
#define CORE_LIBS_PRX_LIBSCENPUNIVERSALDATASYSTEM_NPUNIVERSALDATASYSTEM_HPP

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <new>
#include <optional>
#include <string>
#include <thread>
#include <utility>

#include "SceTypes.hpp"
#include "prx/libSceNpUniversalDataSystem/include/UdsEvent.hpp"
#include "prx/libc/include/General.hpp"

static constexpr int SCE_NP_UNIVERSAL_DATA_SYSTEM_OK = 0;
static constexpr int SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_INVALID_ARGUMENT = -2141900542;
static constexpr int SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_INVALID_HANDLE = -2141900538;
static constexpr int SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_INVALID_PARAM_SIZE = -2141900526;
static constexpr int SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_ALREADY_INITIALIZED = -2141900520;
static constexpr int SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NOT_INITIALIZED = -2141900521;
static constexpr int SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NULL_EVENT = -2141900522;
static constexpr int SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_INVALID_EVENT_NAME = -2141900531;
static constexpr int SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_INVALID_KEY = -2141900524;
static constexpr int SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NULL_VALUE = -2141900523;
static constexpr int SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NULL_OBJECT = -2141900519;
static constexpr int SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NULL_ARRAY = -2141900518;
static constexpr int SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_OUT_OF_MEMORY = -2141900543;

static constexpr int NP_UNIVERSAL_DATA_SYSTEM_CONTEXT_DEFAULT = 1;
static constexpr int NP_UNIVERSAL_DATA_SYSTEM_HANDLE_DEFAULT  = 1;

namespace Uds {

bool SystemInitialized();

inline int CopyText(const char* text, std::string& copied, int unreadable) {
    if (text == nullptr) return unreadable;
    const int result = CopyGuestString_nid_no_patch(text, std::numeric_limits<std::size_t>::max(), copied);
    if (result == 12) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_OUT_OF_MEMORY;
    return result == 0 ? 0 : unreadable;
}

template <typename TValue>
class Owned {
public:
    TValue* Adopt(std::unique_ptr<TValue> value) {
        std::lock_guard lock(mutex);
        auto* pointer = value.get();
        values.emplace(pointer, std::move(value));
        return pointer;
    }

    void Release(const TValue* value) {
        std::unique_ptr<TValue> released;
        std::lock_guard lock(mutex);
        const auto found = values.find(value);
        if (found == values.end()) return;
        released = std::move(found->second);
        values.erase(found);
    }

    bool Contains(const TValue* value) {
        std::lock_guard lock(mutex);
        return values.contains(value);
    }

    template <typename F>
    void ForEach(F&& visit) {
        std::lock_guard lock(mutex);
        for (const auto& [pointer, value] : values) visit(pointer);
    }

    void Clear() {
        std::lock_guard lock(mutex);
        values.clear();
    }

private:
    std::mutex mutex;
    std::map<const TValue*, std::unique_ptr<TValue>> values;
};

struct ContextOwner {
    std::int32_t userId = 0;
    std::uint32_t serviceLabel = 0;
};

std::optional<ContextOwner> FindContext(int context);

class EventPropertyMutex {
public:
    void lock();
    void unlock();
    bool try_lock();
    std::thread::id Owner() const;

private:
    std::recursive_mutex mutex;
};

EventPropertyMutex& PublicEventPropertyMutex();

enum class EventPropertyCheckpoint { TraversalBegin, TraversalEnd, MutationBegin };
using EventPropertyCheckpointHook = void (*)(EventPropertyCheckpoint checkpoint, std::thread::id lockOwner);

std::atomic<EventPropertyCheckpointHook>& EventPropertyCheckpointSlot();
void NotifyEventPropertyCheckpoint(EventPropertyCheckpoint checkpoint);

}

extern "C" void UdsSetEventPropertyCheckpointHook_nid_no_patch(Uds::EventPropertyCheckpointHook hook);

#endif
