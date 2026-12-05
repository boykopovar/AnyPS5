#include "prx/libSceNpUniversalDataSystem/include/Api.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <new>
#include <string>
#include <utility>
#include "NpUniversalDataSystem.hpp"
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"

namespace {

Uds::Owned<NpUniversalDataSystemEventPropertyObject>& objects() {
    static Uds::Owned<NpUniversalDataSystemEventPropertyObject> registry;
    return registry;
}

int checkTarget(const NpUniversalDataSystemEventPropertyObject* object, const char* key, std::string& name) {
    if (object == nullptr) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NULL_OBJECT;
    if (const int error = Uds::CopyText(key, name, SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_INVALID_KEY); error != 0) return error;
    if (name.empty()) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_INVALID_KEY;
    return SCE_NP_UNIVERSAL_DATA_SYSTEM_OK;
}

}

extern "C" {

int APS5_VABI sceNpUniversalDataSystemCreateEventPropertyObject(NpUniversalDataSystemEventPropertyObject** new_object) {
    if (!Uds::SystemInitialized()) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NOT_INITIALIZED;
    if (new_object == nullptr) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_INVALID_ARGUMENT;
    auto* created = objects().Adopt(std::make_unique<NpUniversalDataSystemEventPropertyObject>());
    const bool copied = GuestCopyOut_nid_no_patch(new_object, &created, sizeof(created));
    if (!copied) {
        objects().Release(created);
        return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_INVALID_ARGUMENT;
    }
    return SCE_NP_UNIVERSAL_DATA_SYSTEM_OK;
}

int APS5_VABI sceNpUniversalDataSystemDestroyEventPropertyObject(NpUniversalDataSystemEventPropertyObject* object) {
    if (!Uds::SystemInitialized()) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NOT_INITIALIZED;
    objects().Release(object);
    return SCE_NP_UNIVERSAL_DATA_SYSTEM_OK;
}

int APS5_VABI sceNpUniversalDataSystemEventPropertyObjectSetString(
    NpUniversalDataSystemEventPropertyObject* object, const char* key, const char* value)
{
    if (!Uds::SystemInitialized()) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NOT_INITIALIZED;
    std::string name;
    if (const int error = checkTarget(object, key, name); error != SCE_NP_UNIVERSAL_DATA_SYSTEM_OK) return error;
    key = name.c_str();
    std::string text;
    if (const int error = Uds::CopyText(value, text, SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NULL_VALUE); error != 0) return error;
    object->Set(key, std::move(text));
    return SCE_NP_UNIVERSAL_DATA_SYSTEM_OK;
}

int APS5_VABI sceNpUniversalDataSystemEventPropertyObjectSetInt32(
    NpUniversalDataSystemEventPropertyObject* object, const char* key, int32_t value)
{
    if (!Uds::SystemInitialized()) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NOT_INITIALIZED;
    std::string name;
    if (const int error = checkTarget(object, key, name); error != SCE_NP_UNIVERSAL_DATA_SYSTEM_OK) return error;
    key = name.c_str();
    object->Set(key, value);
    return SCE_NP_UNIVERSAL_DATA_SYSTEM_OK;
}

int APS5_VABI sceNpUniversalDataSystemEventPropertyObjectSetUInt32(
    NpUniversalDataSystemEventPropertyObject* object, const char* key, uint32_t value)
{
    if (!Uds::SystemInitialized()) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NOT_INITIALIZED;
    std::string name;
    if (const int error = checkTarget(object, key, name); error != SCE_NP_UNIVERSAL_DATA_SYSTEM_OK) return error;
    key = name.c_str();
    object->Set(key, value);
    return SCE_NP_UNIVERSAL_DATA_SYSTEM_OK;
}

int APS5_VABI sceNpUniversalDataSystemEventPropertyObjectSetInt64(
    NpUniversalDataSystemEventPropertyObject* object, const char* key, int64_t value)
{
    if (!Uds::SystemInitialized()) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NOT_INITIALIZED;
    std::string name;
    if (const int error = checkTarget(object, key, name); error != SCE_NP_UNIVERSAL_DATA_SYSTEM_OK) return error;
    key = name.c_str();
    object->Set(key, value);
    return SCE_NP_UNIVERSAL_DATA_SYSTEM_OK;
}

int APS5_VABI sceNpUniversalDataSystemEventPropertyObjectSetUInt64(
    NpUniversalDataSystemEventPropertyObject* object, const char* key, uint64_t value)
{
    if (!Uds::SystemInitialized()) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NOT_INITIALIZED;
    std::string name;
    if (const int error = checkTarget(object, key, name); error != SCE_NP_UNIVERSAL_DATA_SYSTEM_OK) return error;
    key = name.c_str();
    object->Set(key, value);
    return SCE_NP_UNIVERSAL_DATA_SYSTEM_OK;
}

int APS5_VABI sceNpUniversalDataSystemEventPropertyObjectSetFloat32(
    NpUniversalDataSystemEventPropertyObject* object, const char* key, float value)
{
    if (!Uds::SystemInitialized()) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NOT_INITIALIZED;
    std::string name;
    if (const int error = checkTarget(object, key, name); error != SCE_NP_UNIVERSAL_DATA_SYSTEM_OK) return error;
    key = name.c_str();
    object->Set(key, value);
    return SCE_NP_UNIVERSAL_DATA_SYSTEM_OK;
}

int APS5_VABI sceNpUniversalDataSystemEventPropertyObjectSetFloat64(
    NpUniversalDataSystemEventPropertyObject* object, const char* key, double value)
{
    if (!Uds::SystemInitialized()) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NOT_INITIALIZED;
    std::string name;
    if (const int error = checkTarget(object, key, name); error != SCE_NP_UNIVERSAL_DATA_SYSTEM_OK) return error;
    key = name.c_str();
    object->Set(key, value);
    return SCE_NP_UNIVERSAL_DATA_SYSTEM_OK;
}

int APS5_VABI sceNpUniversalDataSystemEventPropertyObjectSetBool(
    NpUniversalDataSystemEventPropertyObject* object, const char* key, bool value)
{
    if (!Uds::SystemInitialized()) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NOT_INITIALIZED;
    std::string name;
    if (const int error = checkTarget(object, key, name); error != SCE_NP_UNIVERSAL_DATA_SYSTEM_OK) return error;
    key = name.c_str();
    object->Set(key, value);
    return SCE_NP_UNIVERSAL_DATA_SYSTEM_OK;
}

int APS5_VABI sceNpUniversalDataSystemEventPropertyObjectSetBinary(
    NpUniversalDataSystemEventPropertyObject* object, const char* key, const void* value, size_t value_size)
{
    if (!Uds::SystemInitialized()) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NOT_INITIALIZED;
    std::string name;
    if (const int error = checkTarget(object, key, name); error != SCE_NP_UNIVERSAL_DATA_SYSTEM_OK) return error;
    key = name.c_str();
    if (value == nullptr) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NULL_VALUE;
    Uds::Binary bytes;
    if (value_size > bytes.max_size()) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_OUT_OF_MEMORY;
    try {
        bytes.resize(value_size);
    } catch (const std::bad_alloc&) {
        return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_OUT_OF_MEMORY;
    }
    if (!GuestCopyIn_nid_no_patch(bytes.data(), value, value_size)) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NULL_VALUE;
    object->Set(key, std::move(bytes));
    return SCE_NP_UNIVERSAL_DATA_SYSTEM_OK;
}

int APS5_VABI sceNpUniversalDataSystemEventPropertyObjectSetObject(
    NpUniversalDataSystemEventPropertyObject* object,
    const char* key,
    const NpUniversalDataSystemEventPropertyObject* value,
    NpUniversalDataSystemEventPropertyObject** value_ptr)
{
    if (!Uds::SystemInitialized()) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NOT_INITIALIZED;
    std::string name;
    if (const int error = checkTarget(object, key, name); error != SCE_NP_UNIVERSAL_DATA_SYSTEM_OK) return error;
    key = name.c_str();
    auto child = std::make_shared<NpUniversalDataSystemEventPropertyObject>(value != nullptr ? value->Clone() : NpUniversalDataSystemEventPropertyObject{});
    if (value_ptr != nullptr) {
        auto* pointer = child.get();
        const bool copied = GuestCopyOut_nid_no_patch(value_ptr, &pointer, sizeof(pointer));
        if (!copied) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_INVALID_ARGUMENT;
    }
    object->Set(key, std::move(child));
    return SCE_NP_UNIVERSAL_DATA_SYSTEM_OK;
}

int APS5_VABI sceNpUniversalDataSystemEventPropertyObjectSetArray(
    NpUniversalDataSystemEventPropertyObject* object,
    const char* key,
    const NpUniversalDataSystemEventPropertyArray* value,
    NpUniversalDataSystemEventPropertyArray** value_ptr)
{
    if (!Uds::SystemInitialized()) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NOT_INITIALIZED;
    std::string name;
    if (const int error = checkTarget(object, key, name); error != SCE_NP_UNIVERSAL_DATA_SYSTEM_OK) return error;
    key = name.c_str();
    auto child = std::make_shared<NpUniversalDataSystemEventPropertyArray>(value != nullptr ? value->Clone() : NpUniversalDataSystemEventPropertyArray{});
    if (value_ptr != nullptr) {
        auto* pointer = child.get();
        const bool copied = GuestCopyOut_nid_no_patch(value_ptr, &pointer, sizeof(pointer));
        if (!copied) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_INVALID_ARGUMENT;
    }
    object->Set(key, std::move(child));
    return SCE_NP_UNIVERSAL_DATA_SYSTEM_OK;
}

}
