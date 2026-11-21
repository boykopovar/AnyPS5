#include "prx/libSceNpUniversalDataSystem/include/Api.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <new>
#include <stdexcept>
#include <string>
#include <utility>
#include "NpUniversalDataSystem.hpp"
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"

namespace Uds {

namespace {
thread_local int eventPropertyMutexDepth = 0;
}

Owned<NpUniversalDataSystemEventPropertyArray>& PublicEventPropertyArrays() {
    static Owned<NpUniversalDataSystemEventPropertyArray> registry;
    return registry;
}

EventPropertyMutex& PublicEventPropertyMutex() {
    static EventPropertyMutex mutex;
    return mutex;
}

void EventPropertyMutex::lock() {
    mutex.lock();
    ++eventPropertyMutexDepth;
}

void EventPropertyMutex::unlock() {
    --eventPropertyMutexDepth;
    mutex.unlock();
}

bool EventPropertyMutex::try_lock() {
    if (!mutex.try_lock()) return false;
    ++eventPropertyMutexDepth;
    return true;
}

std::thread::id EventPropertyMutex::Owner() const {
    return eventPropertyMutexDepth > 0 ? std::this_thread::get_id() : std::thread::id{};
}

std::atomic<EventPropertyCheckpointHook>& EventPropertyCheckpointSlot() {
    static std::atomic<EventPropertyCheckpointHook> slot{nullptr};
    return slot;
}

void NotifyEventPropertyCheckpoint(EventPropertyCheckpoint checkpoint) {
    const auto hook = EventPropertyCheckpointSlot().load(std::memory_order_acquire);
    if (hook != nullptr) hook(checkpoint, PublicEventPropertyMutex().Owner());
}

Owned<NpUniversalDataSystemEventPropertyObject>& PublicEventPropertyObjects();

bool PublicObjectIsLive(const void* target);

Owned<NpUniversalDataSystemEvent>& PublicEvents();

}

namespace {

bool ValueHoldsArray(const Uds::Value& value, const void* target);

bool ArrayHoldsArray(const NpUniversalDataSystemEventPropertyArray* array, const void* target) {
    if (array == target) return true;
    for (const auto& value : array->values) {
        if (ValueHoldsArray(value, target)) return true;
    }
    return false;
}

bool ObjectHoldsArray(const NpUniversalDataSystemEventPropertyObject* object, const void* target) {
    for (const auto& [key, value] : object->properties) {
        if (ValueHoldsArray(value, target)) return true;
    }
    return false;
}

bool ValueHoldsArray(const Uds::Value& value, const void* target) {
    if (const auto* object = std::get_if<std::shared_ptr<NpUniversalDataSystemEventPropertyObject>>(&value)) {
        return ObjectHoldsArray(object->get(), target);
    }
    if (const auto* array = std::get_if<std::shared_ptr<NpUniversalDataSystemEventPropertyArray>>(&value)) {
        return ArrayHoldsArray(array->get(), target);
    }
    return false;
}

}

namespace Uds {

bool PublicArrayIsLive(const void* target) {
    NotifyEventPropertyCheckpoint(EventPropertyCheckpoint::TraversalBegin);
    bool found = false;
    PublicEventPropertyArrays().ForEach([&](const auto* root) {
        if (!found && ArrayHoldsArray(root, target)) found = true;
    });
    if (!found) {
        PublicEventPropertyObjects().ForEach([&](const auto* root) {
            if (!found && ObjectHoldsArray(root, target)) found = true;
        });
    }
    if (!found) {
        PublicEvents().ForEach([&](const auto* root) {
            if (!found && ObjectHoldsArray(&root->properties, target)) found = true;
        });
    }
    NotifyEventPropertyCheckpoint(EventPropertyCheckpoint::TraversalEnd);
    return found;
}

}

extern "C" {

int APS5_VABI sceNpUniversalDataSystemCreateEventPropertyArray(NpUniversalDataSystemEventPropertyArray** new_array) {
    if (!Uds::SystemInitialized()) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NOT_INITIALIZED;
    std::lock_guard<Uds::EventPropertyMutex> propertyLock(Uds::PublicEventPropertyMutex());
    if (new_array == nullptr) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_INVALID_ARGUMENT;
    auto* created = Uds::PublicEventPropertyArrays().Adopt(std::make_unique<NpUniversalDataSystemEventPropertyArray>());
    const bool copied = GuestCopyOut_nid_no_patch(new_array, &created, sizeof(created));
    if (!copied) {
        Uds::PublicEventPropertyArrays().Release(created);
        return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_INVALID_ARGUMENT;
    }
    return SCE_NP_UNIVERSAL_DATA_SYSTEM_OK;
}

int APS5_VABI sceNpUniversalDataSystemDestroyEventPropertyArray(NpUniversalDataSystemEventPropertyArray* array) {
    if (!Uds::SystemInitialized()) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NOT_INITIALIZED;
    std::lock_guard<Uds::EventPropertyMutex> propertyLock(Uds::PublicEventPropertyMutex());
    Uds::PublicEventPropertyArrays().Release(array);
    return SCE_NP_UNIVERSAL_DATA_SYSTEM_OK;
}

int APS5_VABI sceNpUniversalDataSystemEventPropertyArraySetString(
    NpUniversalDataSystemEventPropertyArray* array, const char* value)
{
    if (!Uds::SystemInitialized()) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NOT_INITIALIZED;
    std::lock_guard<Uds::EventPropertyMutex> propertyLock(Uds::PublicEventPropertyMutex());
    if (array == nullptr || !Uds::PublicArrayIsLive(array)) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NULL_ARRAY;
    std::string text;
    if (const int error = Uds::CopyText(value, text, SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NULL_VALUE); error != 0) return error;
    array->Add(std::move(text));
    return SCE_NP_UNIVERSAL_DATA_SYSTEM_OK;
}

int APS5_VABI sceNpUniversalDataSystemEventPropertyArraySetInt32(
    NpUniversalDataSystemEventPropertyArray* array, int32_t value)
{
    if (!Uds::SystemInitialized()) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NOT_INITIALIZED;
    std::lock_guard<Uds::EventPropertyMutex> propertyLock(Uds::PublicEventPropertyMutex());
    if (array == nullptr || !Uds::PublicArrayIsLive(array)) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NULL_ARRAY;
    array->Add(value);
    return SCE_NP_UNIVERSAL_DATA_SYSTEM_OK;
}

int APS5_VABI sceNpUniversalDataSystemEventPropertyArraySetUInt32(
    NpUniversalDataSystemEventPropertyArray* array, uint32_t value)
{
    if (!Uds::SystemInitialized()) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NOT_INITIALIZED;
    std::lock_guard<Uds::EventPropertyMutex> propertyLock(Uds::PublicEventPropertyMutex());
    if (array == nullptr || !Uds::PublicArrayIsLive(array)) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NULL_ARRAY;
    array->Add(value);
    return SCE_NP_UNIVERSAL_DATA_SYSTEM_OK;
}

int APS5_VABI sceNpUniversalDataSystemEventPropertyArraySetInt64(
    NpUniversalDataSystemEventPropertyArray* array, int64_t value)
{
    if (!Uds::SystemInitialized()) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NOT_INITIALIZED;
    std::lock_guard<Uds::EventPropertyMutex> propertyLock(Uds::PublicEventPropertyMutex());
    if (array == nullptr || !Uds::PublicArrayIsLive(array)) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NULL_ARRAY;
    array->Add(value);
    return SCE_NP_UNIVERSAL_DATA_SYSTEM_OK;
}

int APS5_VABI sceNpUniversalDataSystemEventPropertyArraySetUInt64(
    NpUniversalDataSystemEventPropertyArray* array, uint64_t value)
{
    if (!Uds::SystemInitialized()) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NOT_INITIALIZED;
    std::lock_guard<Uds::EventPropertyMutex> propertyLock(Uds::PublicEventPropertyMutex());
    if (array == nullptr || !Uds::PublicArrayIsLive(array)) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NULL_ARRAY;
    array->Add(value);
    return SCE_NP_UNIVERSAL_DATA_SYSTEM_OK;
}

int APS5_VABI sceNpUniversalDataSystemEventPropertyArraySetFloat32(
    NpUniversalDataSystemEventPropertyArray* array, float value)
{
    if (!Uds::SystemInitialized()) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NOT_INITIALIZED;
    std::lock_guard<Uds::EventPropertyMutex> propertyLock(Uds::PublicEventPropertyMutex());
    if (array == nullptr || !Uds::PublicArrayIsLive(array)) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NULL_ARRAY;
    array->Add(value);
    return SCE_NP_UNIVERSAL_DATA_SYSTEM_OK;
}

int APS5_VABI sceNpUniversalDataSystemEventPropertyArraySetFloat64(
NpUniversalDataSystemEventPropertyArray* array, double value)
{
    if (!Uds::SystemInitialized()) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NOT_INITIALIZED;
    std::lock_guard<Uds::EventPropertyMutex> propertyLock(Uds::PublicEventPropertyMutex());
    if (array == nullptr || !Uds::PublicArrayIsLive(array)) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NULL_ARRAY;
    array->Add(value);
    return SCE_NP_UNIVERSAL_DATA_SYSTEM_OK;
}

int APS5_VABI sceNpUniversalDataSystemEventPropertyArraySetBool(
    NpUniversalDataSystemEventPropertyArray* array, bool value)
{
    if (!Uds::SystemInitialized()) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NOT_INITIALIZED;
    std::lock_guard<Uds::EventPropertyMutex> propertyLock(Uds::PublicEventPropertyMutex());
    if (array == nullptr || !Uds::PublicArrayIsLive(array)) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NULL_ARRAY;
    array->Add(value);
    return SCE_NP_UNIVERSAL_DATA_SYSTEM_OK;
}

int APS5_VABI sceNpUniversalDataSystemEventPropertyArraySetBinary(
    NpUniversalDataSystemEventPropertyArray* array, const void* value, size_t value_size)
{
    if (!Uds::SystemInitialized()) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NOT_INITIALIZED;
    std::lock_guard<Uds::EventPropertyMutex> propertyLock(Uds::PublicEventPropertyMutex());
    if (array == nullptr || !Uds::PublicArrayIsLive(array)) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NULL_ARRAY;
    if (value == nullptr) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NULL_VALUE;
    Uds::Binary bytes;
    try {
        bytes.resize(value_size);
    } catch (const std::bad_alloc&) {
        return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_OUT_OF_MEMORY;
    } catch (const std::length_error&) {
        return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_OUT_OF_MEMORY;
    }
    if (!GuestCopyIn_nid_no_patch(bytes.data(), value, value_size)) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NULL_VALUE;
    array->Add(std::move(bytes));
    return SCE_NP_UNIVERSAL_DATA_SYSTEM_OK;
}

int APS5_VABI sceNpUniversalDataSystemEventPropertyArraySetObject(
    NpUniversalDataSystemEventPropertyArray* array,
    const NpUniversalDataSystemEventPropertyObject* value,
    NpUniversalDataSystemEventPropertyObject** value_ptr)
{
    if (!Uds::SystemInitialized()) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NOT_INITIALIZED;
    std::lock_guard<Uds::EventPropertyMutex> propertyLock(Uds::PublicEventPropertyMutex());
    if (array == nullptr || !Uds::PublicArrayIsLive(array)) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NULL_ARRAY;
    if (value != nullptr && !Uds::PublicObjectIsLive(value)) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NULL_OBJECT;
    auto child = std::make_shared<NpUniversalDataSystemEventPropertyObject>(value != nullptr ? value->Clone() : NpUniversalDataSystemEventPropertyObject{});
    if (value_ptr != nullptr) {
        auto* pointer = child.get();
        const bool copied = GuestCopyOut_nid_no_patch(value_ptr, &pointer, sizeof(pointer));
        if (!copied) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_INVALID_ARGUMENT;
    }
    array->Add(std::move(child));
    return SCE_NP_UNIVERSAL_DATA_SYSTEM_OK;
}

int APS5_VABI sceNpUniversalDataSystemEventPropertyArraySetArray(
    NpUniversalDataSystemEventPropertyArray* array,
    const NpUniversalDataSystemEventPropertyArray* value,
    NpUniversalDataSystemEventPropertyArray** value_ptr)
{
    if (!Uds::SystemInitialized()) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NOT_INITIALIZED;
    std::lock_guard<Uds::EventPropertyMutex> propertyLock(Uds::PublicEventPropertyMutex());
    if (array == nullptr || !Uds::PublicArrayIsLive(array)) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NULL_ARRAY;
    if (value != nullptr && !Uds::PublicArrayIsLive(value)) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NULL_ARRAY;
    auto child = std::make_shared<NpUniversalDataSystemEventPropertyArray>(value != nullptr ? value->Clone() : NpUniversalDataSystemEventPropertyArray{});
    if (value_ptr != nullptr) {
        auto* pointer = child.get();
        const bool copied = GuestCopyOut_nid_no_patch(value_ptr, &pointer, sizeof(pointer));
        if (!copied) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_INVALID_ARGUMENT;
    }
    array->Add(std::move(child));
    return SCE_NP_UNIVERSAL_DATA_SYSTEM_OK;
}

}

extern "C" void UdsSetEventPropertyCheckpointHook_nid_no_patch(Uds::EventPropertyCheckpointHook hook) {
    Uds::EventPropertyCheckpointSlot().store(hook, std::memory_order_release);
}
