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

Uds::Owned<NpUniversalDataSystemEventPropertyArray>& arrays() {
    static Uds::Owned<NpUniversalDataSystemEventPropertyArray> registry;
    return registry;
}

}

extern "C" {

int APS5_VABI sceNpUniversalDataSystemCreateEventPropertyArray(NpUniversalDataSystemEventPropertyArray** new_array) {
    if (!Uds::SystemInitialized()) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NOT_INITIALIZED;
    if (new_array == nullptr) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_INVALID_ARGUMENT;
    auto* created = arrays().Adopt(std::make_unique<NpUniversalDataSystemEventPropertyArray>());
    const bool copied = GuestCopyOut_nid_no_patch(new_array, &created, sizeof(created));
    if (!copied) {
        arrays().Release(created);
        return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_INVALID_ARGUMENT;
    }
    return SCE_NP_UNIVERSAL_DATA_SYSTEM_OK;
}

int APS5_VABI sceNpUniversalDataSystemDestroyEventPropertyArray(NpUniversalDataSystemEventPropertyArray* array) {
    if (!Uds::SystemInitialized()) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NOT_INITIALIZED;
    arrays().Release(array);
    return SCE_NP_UNIVERSAL_DATA_SYSTEM_OK;
}

int APS5_VABI sceNpUniversalDataSystemEventPropertyArraySetString(
    NpUniversalDataSystemEventPropertyArray* array, const char* value)
{
    if (!Uds::SystemInitialized()) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NOT_INITIALIZED;
    if (array == nullptr) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NULL_ARRAY;
    std::string text;
    if (const int error = Uds::CopyText(value, text, SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NULL_VALUE); error != 0) return error;
    array->Add(std::move(text));
    return SCE_NP_UNIVERSAL_DATA_SYSTEM_OK;
}

int APS5_VABI sceNpUniversalDataSystemEventPropertyArraySetInt32(
    NpUniversalDataSystemEventPropertyArray* array, int32_t value)
{
    if (!Uds::SystemInitialized()) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NOT_INITIALIZED;
    if (array == nullptr) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NULL_ARRAY;
    array->Add(value);
    return SCE_NP_UNIVERSAL_DATA_SYSTEM_OK;
}

int APS5_VABI sceNpUniversalDataSystemEventPropertyArraySetUInt32(
    NpUniversalDataSystemEventPropertyArray* array, uint32_t value)
{
    if (!Uds::SystemInitialized()) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NOT_INITIALIZED;
    if (array == nullptr) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NULL_ARRAY;
    array->Add(value);
    return SCE_NP_UNIVERSAL_DATA_SYSTEM_OK;
}

int APS5_VABI sceNpUniversalDataSystemEventPropertyArraySetInt64(
    NpUniversalDataSystemEventPropertyArray* array, int64_t value)
{
    if (!Uds::SystemInitialized()) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NOT_INITIALIZED;
    if (array == nullptr) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NULL_ARRAY;
    array->Add(value);
    return SCE_NP_UNIVERSAL_DATA_SYSTEM_OK;
}

int APS5_VABI sceNpUniversalDataSystemEventPropertyArraySetUInt64(
    NpUniversalDataSystemEventPropertyArray* array, uint64_t value)
{
    if (!Uds::SystemInitialized()) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NOT_INITIALIZED;
    if (array == nullptr) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NULL_ARRAY;
    array->Add(value);
    return SCE_NP_UNIVERSAL_DATA_SYSTEM_OK;
}

int APS5_VABI sceNpUniversalDataSystemEventPropertyArraySetFloat32(
    NpUniversalDataSystemEventPropertyArray* array, float value)
{
    if (!Uds::SystemInitialized()) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NOT_INITIALIZED;
    if (array == nullptr) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NULL_ARRAY;
    array->Add(value);
    return SCE_NP_UNIVERSAL_DATA_SYSTEM_OK;
}

int APS5_VABI sceNpUniversalDataSystemEventPropertyArraySetFloat64(
NpUniversalDataSystemEventPropertyArray* array, double value)
{
    if (!Uds::SystemInitialized()) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NOT_INITIALIZED;
    if (array == nullptr) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NULL_ARRAY;
    array->Add(value);
    return SCE_NP_UNIVERSAL_DATA_SYSTEM_OK;
}

int APS5_VABI sceNpUniversalDataSystemEventPropertyArraySetBool(
    NpUniversalDataSystemEventPropertyArray* array, bool value)
{
    if (!Uds::SystemInitialized()) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NOT_INITIALIZED;
    if (array == nullptr) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NULL_ARRAY;
    array->Add(value);
    return SCE_NP_UNIVERSAL_DATA_SYSTEM_OK;
}

int APS5_VABI sceNpUniversalDataSystemEventPropertyArraySetBinary(
    NpUniversalDataSystemEventPropertyArray* array, const void* value, size_t value_size)
{
    if (!Uds::SystemInitialized()) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NOT_INITIALIZED;
    if (array == nullptr) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NULL_ARRAY;
    if (value == nullptr) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NULL_VALUE;
    Uds::Binary bytes;
    if (value_size > bytes.max_size()) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_OUT_OF_MEMORY;
    try {
        bytes.resize(value_size);
    } catch (const std::bad_alloc&) {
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
    if (array == nullptr) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NULL_ARRAY;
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
    if (array == nullptr) return SCE_NP_UNIVERSAL_DATA_SYSTEM_ERROR_NULL_ARRAY;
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
