#include "prx/libc/include/general/ExportMacros.hpp"
#include "prx/libSceContentSearch/include/InventoryExports.hpp"
#include "prx/libSceContentSearch/include/Api.hpp"
#include "prx/libSceUserService/UserService.hpp"
#include "prx/libkernel_sys/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include <cstdint>
#include <cstddef>
#include <limits>
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"
#include <atomic>
#include <cstring>
#include <mutex>
#include <stdexcept>
#include <string>

namespace {
std::atomic<bool> g_initialized{false};

constexpr int ErrorNotInitialized = static_cast<int>(0x809D1001u);
constexpr int ErrorAlreadyInitialized = static_cast<int>(0x809D1002u);
constexpr int ErrorInvalidArgument = static_cast<int>(0x809D1003u);
constexpr int ErrorLimitTooBig = static_cast<int>(0x809D100Au);
constexpr int ErrorLegacyServiceUnavailable = static_cast<int>(0x809D100Du);
constexpr int ErrorServiceUnavailable = static_cast<int>(0x809D0002u);
constexpr std::uint32_t MaxSearchLimit = 92;
constexpr std::size_t MetadataFieldScanLimit = 256;
constexpr std::uint32_t DirectServiceErrorSdk = 0x06500000;
constexpr std::int64_t LibraryUpdateId = 0;
constexpr int ErrorAvEventState = static_cast<int>(0x809D1014u);
constexpr std::uint32_t AvContentCreatedEventType = 0x1000001D;

std::mutex g_avEventMutex;
bool g_avEventConditionAdded = false;

bool IsContentColumn(std::int32_t column) {
    switch (column) {
    case 1: case 2: case 3: case 4: case 5: case 6: case 7: case 9: case 10: case 11: case 12: case 14: return true;
    default: return false;
    }
}

bool IsSortColumn(std::int32_t column) {
    switch (column) {
    case 1: case 4: case 5: case 6: case 9: case 10: return true;
    default: return false;
    }
}

bool IsConnector(std::int32_t connector) { return connector >= 0 && connector <= 2; }

bool IsSpecialMetadataField(const char* field) {
    std::string text;
    if (CopyGuestString_nid_no_patch(field, MetadataFieldScanLimit, text) != 0) return false;
    return text == "timestamp" || text == "timeline_tag" || text == "constant_tag";
}

template <typename T>
bool ReadGuestElement(T& value, const T* elements, std::size_t index) {
    const auto base = reinterpret_cast<std::uintptr_t>(elements);
    if (!base || index > (std::numeric_limits<std::uintptr_t>::max() - base) / sizeof(T)) return false;
    return GuestCopyIn_nid_no_patch(&value, reinterpret_cast<const void*>(base + index * sizeof(T)), sizeof(T));
}

bool ValidateColumnSets(const char* funcName, const ContentSearchContentColumnSet* columnSet, std::uint32_t columnSetLength) {
    if (columnSet == nullptr && columnSetLength != 0) throw std::invalid_argument(std::string(funcName) + ": null column set");
    for (std::uint32_t i = 0; i < columnSetLength; ++i) {
        ContentSearchContentColumnSet set{};
        if (!ReadGuestElement(set, columnSet, i)) return false;
        if (set.columns == nullptr || set.columns_length <= 0) throw std::invalid_argument(std::string(funcName) + ": empty column set");
        if (!IsConnector(set.logical_connector)) throw std::invalid_argument(std::string(funcName) + ": unknown logical connector " + std::to_string(set.logical_connector));
        for (std::int32_t j = 0; j < set.columns_length; ++j) {
            ContentSearchContentColumn column{};
            if (!ReadGuestElement(column, set.columns, static_cast<std::size_t>(j))) return false;
            if (!IsContentColumn(column.column_type)) throw std::invalid_argument(std::string(funcName) + ": unknown column " + std::to_string(column.column_type));
            if (column.column_operator < 0 || column.column_operator > 5) throw std::invalid_argument(std::string(funcName) + ": unknown column operator " + std::to_string(column.column_operator));
            if (column.value == nullptr) throw std::invalid_argument(std::string(funcName) + ": null column value");
            if (!IsConnector(column.logical_connector)) throw std::invalid_argument(std::string(funcName) + ": unknown logical connector " + std::to_string(column.logical_connector));
        }
    }
    return true;
}

bool ValidateOrderBy(const char* funcName, const ContentSearchContentOrderByCondition* orderByConditions, std::uint32_t orderByConditionsLength) {
    if (orderByConditions == nullptr && orderByConditionsLength != 0) throw std::invalid_argument(std::string(funcName) + ": null order-by conditions");
    for (std::uint32_t i = 0; i < orderByConditionsLength; ++i) {
        ContentSearchContentOrderByCondition condition{};
        if (!ReadGuestElement(condition, orderByConditions, i)) return false;
        if (!IsSortColumn(condition.column_type)) throw std::invalid_argument(std::string(funcName) + ": unknown sort column " + std::to_string(condition.column_type));
        if (condition.sort_type != 0 && condition.sort_type != 1) throw std::invalid_argument(std::string(funcName) + ": unknown sort type " + std::to_string(condition.sort_type));
    }
    return true;
}

}

extern "C" {

int APS5_VABI sceContentSearchAddAvContentCreatedEventCondition(std::int32_t first, std::int32_t second) {
    if (!g_initialized.load()) return ErrorNotInitialized;
    if (first != 1 || second != 1) return ErrorInvalidArgument;
    std::lock_guard lock(g_avEventMutex);
    g_avEventConditionAdded = true;
    return 0;
}

int APS5_VABI sceContentSearchDisableAvContentCreatedEvent(void) {
    if (!g_initialized.load()) return ErrorNotInitialized;
    return ErrorAvEventState;
}

int APS5_VABI sceContentSearchEnableAvContentCreatedEvent(void) {
    if (!g_initialized.load()) return ErrorNotInitialized;
    std::lock_guard lock(g_avEventMutex);
    if (!g_avEventConditionAdded) return ErrorAvEventState;
    return ErrorServiceUnavailable;
}

int APS5_VABI sceContentSearchGetContentIdByAvContentCreatedEvent(const void* event, std::uint64_t* contentId) {
    if (!g_initialized.load()) return ErrorNotInitialized;
    if (!event || !contentId) return ErrorInvalidArgument;
    unsigned char record[12];
    if (!GuestCopyIn_nid_no_patch(record, event, sizeof(record))) return ErrorInvalidArgument;
    std::uint32_t type;
    std::memcpy(&type, record, sizeof(type));
    if (type != AvContentCreatedEventType) return ErrorInvalidArgument;
    std::uint64_t id;
    std::memcpy(&id, record + 4, sizeof(id));
    return GuestCopyOut_nid_no_patch(contentId, &id, sizeof(id)) ? 0 : ErrorInvalidArgument;
}


int APS5_VABI sceContentSearchInit(const ContentSearchInitParam* init_param) {
    if (g_initialized.load()) return ErrorAlreadyInitialized;
    if (init_param == nullptr) return ErrorInvalidArgument;
    ContentSearchInitParam localParam{};
    if (!GuestCopyIn_nid_no_patch(&localParam, init_param, sizeof(localParam)) || localParam.memory_size == 0 || localParam.memory_size % 16384 != 0) return ErrorInvalidArgument;
    bool expected = false;
    if (!g_initialized.compare_exchange_strong(expected, true)) return ErrorAlreadyInitialized;
    return 0;
}

int APS5_VABI sceContentSearchCloseMetadata(std::int32_t metadataId) {
    if (!g_initialized.load()) return ErrorNotInitialized;
    return ErrorInvalidArgument;
}

int APS5_VABI sceContentSearchGetMetadataFieldInfo(std::int32_t metadataId, const char* field, std::int32_t* metadataType, std::int32_t* size) {
    if (!g_initialized.load()) return ErrorNotInitialized;
    if (field == nullptr || metadataType == nullptr || size == nullptr) return ErrorInvalidArgument;
    if (metadataId < 0 || metadataId >= 16) return ErrorInvalidArgument;
    if (IsSpecialMetadataField(field)) {
        NotImplemented_nid_no_patch(__func__);
        return 0;
    }
    return ErrorInvalidArgument;
}

int APS5_VABI sceContentSearchGetMetadataValue(std::int32_t metadataId, const char* field, void* value) {
    if (!g_initialized.load()) return ErrorNotInitialized;
    if (field == nullptr || value == nullptr) return ErrorInvalidArgument;
    if (metadataId < 0 || metadataId >= 16) return ErrorInvalidArgument;
    if (IsSpecialMetadataField(field)) {
        NotImplemented_nid_no_patch(__func__);
        return 0;
    }
    return ErrorInvalidArgument;
}

int APS5_VABI sceContentSearchOpenMetadata(const char* filePath, std::int32_t* metadataId) {
    if (!g_initialized.load()) return ErrorNotInitialized;
    if (filePath == nullptr || metadataId == nullptr) return ErrorInvalidArgument;
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceContentSearchSearchContent(const ContentSearchContentColumnSet* columnSet, std::uint32_t columnSetLength, const ContentSearchContentOrderByCondition* orderByConditions, std::uint32_t orderByConditionsLength, std::uint32_t offset, std::uint32_t limit, std::int64_t* numOfContent, void* infos, std::int64_t* lastUpdateId) {
    (void)offset;
    if (!g_initialized.load()) return ErrorNotInitialized;
    if ((columnSet == nullptr) != (columnSetLength == 0) || (orderByConditions == nullptr) != (orderByConditionsLength == 0) || limit == 0) return ErrorInvalidArgument;
    if (limit > MaxSearchLimit) return ErrorLimitTooBig;
    if (numOfContent == nullptr || lastUpdateId == nullptr || infos == nullptr) return ErrorInvalidArgument;
    if (!ValidateColumnSets(__func__, columnSet, columnSetLength) || !ValidateOrderBy(__func__, orderByConditions, orderByConditionsLength)) return ErrorInvalidArgument;
    if (!GuestWritable_nid_no_patch(numOfContent, sizeof(*numOfContent)) || !GuestWritable_nid_no_patch(lastUpdateId, sizeof(*lastUpdateId))) return ErrorInvalidArgument;
    const std::int64_t zero = 0;
    const std::int64_t updateId = LibraryUpdateId;
    if (!GuestCopyOut_nid_no_patch(numOfContent, &zero, sizeof(zero))) return ErrorInvalidArgument;
    if (!GuestCopyOut_nid_no_patch(lastUpdateId, &updateId, sizeof(updateId))) return ErrorInvalidArgument;
    return 0;
}

int APS5_VABI sceContentSearchGetContentLastUpdateId(std::int64_t* lastUpdateId) {
    if (!g_initialized.load()) return ErrorNotInitialized;
    if (lastUpdateId == nullptr) return ErrorInvalidArgument;
    const std::int64_t val = LibraryUpdateId;
    if (!GuestCopyOut_nid_no_patch(lastUpdateId, &val, sizeof(val))) return ErrorInvalidArgument;
    return 0;
}

int APS5_VABI sceContentSearchOpenMetadataByContentId(std::int64_t contentId, std::int32_t* metadataId) {
    (void)contentId;
    if (!g_initialized.load()) return ErrorNotInitialized;
    if (metadataId == nullptr) return ErrorInvalidArgument;
    return ErrorInvalidArgument;
}

int APS5_VABI sceContentSearchGetTotalContentSize(const ContentSearchContentColumnSet* columnSet, std::uint32_t columnSetLength, std::int64_t* size, std::int64_t* lastUpdateId) {
    if (!g_initialized.load()) return ErrorNotInitialized;
    if ((columnSet == nullptr) != (columnSetLength == 0) || size == nullptr || lastUpdateId == nullptr) return ErrorInvalidArgument;
    if (!ValidateColumnSets(__func__, columnSet, columnSetLength)) return ErrorInvalidArgument;
    const std::int64_t zero = 0;
    const std::int64_t updateId = LibraryUpdateId;
    if (!GuestCopyOut_nid_no_patch(size, &zero, sizeof(zero))) return ErrorInvalidArgument;
    if (!GuestCopyOut_nid_no_patch(lastUpdateId, &updateId, sizeof(updateId))) return ErrorInvalidArgument;
    return 0;
}

int APS5_VABI sceContentSearchGetNumOfContent(const ContentSearchContentColumnSet* columnSet, std::uint32_t columnSetLength, std::int64_t* numOfContent, std::int64_t* lastUpdateId) {
    if (!g_initialized.load()) return ErrorNotInitialized;
    if ((columnSet == nullptr) != (columnSetLength == 0) || numOfContent == nullptr || lastUpdateId == nullptr) return ErrorInvalidArgument;
    if (!ValidateColumnSets(__func__, columnSet, columnSetLength)) return ErrorInvalidArgument;
    const std::int64_t zero = 0;
    const std::int64_t updateId = LibraryUpdateId;
    if (!GuestCopyOut_nid_no_patch(numOfContent, &zero, sizeof(zero))) return ErrorInvalidArgument;
    if (!GuestCopyOut_nid_no_patch(lastUpdateId, &updateId, sizeof(updateId))) return ErrorInvalidArgument;
    return 0;
}

int APS5_VABI sceContentSearchTerm(void) {
    std::lock_guard lock(g_avEventMutex);
    bool expected = true;
    if (!g_initialized.compare_exchange_strong(expected, false)) return ErrorNotInitialized;
    g_avEventConditionAdded = false;
    return 0;
}

int APS5_VABI sceContentBinderEnd() {
    return static_cast<int>(0x809D000F);
}
int APS5_VABI sceContentBinderGetNumOfDifference() {
    return static_cast<int>(0x809D000F);
}
int APS5_VABI sceContentBinderInitialize() {
    return static_cast<int>(0x809D000F);
}
int APS5_VABI sceContentBinderIsUpdated() {
    return static_cast<int>(0x809D000F);
}
int APS5_VABI sceContentBinderReset() {
    return static_cast<int>(0x809D000F);
}
int APS5_VABI sceContentBinderSearchDifference() {
    return static_cast<int>(0x809D000F);
}
int APS5_VABI sceContentBinderStart() {
    return static_cast<int>(0x809D000F);
}
int APS5_VABI sceContentBinderTerminate() {
    return static_cast<int>(0x809D000F);
}
int APS5_VABI sceContentSearchGetApplicationLastUpdateId(std::int64_t* lastUpdateId) {
    if (!g_initialized.load()) return ErrorNotInitialized;
    if (lastUpdateId == nullptr) return ErrorInvalidArgument;
    const std::int64_t val = LibraryUpdateId;
    if (!GuestCopyOut_nid_no_patch(lastUpdateId, &val, sizeof(val))) return ErrorInvalidArgument;
    return 0;
}
int APS5_VABI sceContentSearchGetMyApplicationIndex(std::int32_t* index) {
    if (!g_initialized.load()) return ErrorNotInitialized;
    if (index == nullptr) return ErrorInvalidArgument;
    const std::int32_t zero = 0;
    if (!GuestCopyOut_nid_no_patch(index, &zero, sizeof(zero))) return ErrorInvalidArgument;
    return ErrorServiceUnavailable;
}
int APS5_VABI sceContentSearchGetNumOfApplication(const ContentSearchContentColumnSet* columnSet, std::uint32_t columnSetLength, const ContentSearchContentOrderByCondition* orderByConditions, std::uint32_t orderByConditionsLength, std::int64_t* numOfApplication, std::int64_t* lastUpdateId) {
    if (!g_initialized.load()) return ErrorNotInitialized;
    if ((columnSet == nullptr) != (columnSetLength == 0) || (orderByConditions == nullptr) != (orderByConditionsLength == 0) || numOfApplication == nullptr || lastUpdateId == nullptr) return ErrorInvalidArgument;
    if (!ValidateColumnSets(__func__, columnSet, columnSetLength) || !ValidateOrderBy(__func__, orderByConditions, orderByConditionsLength)) return ErrorInvalidArgument;
    if (!GuestWritable_nid_no_patch(numOfApplication, sizeof(*numOfApplication)) || !GuestWritable_nid_no_patch(lastUpdateId, sizeof(*lastUpdateId))) return ErrorInvalidArgument;
    const std::int64_t zero = 0;
    const std::int64_t updateId = LibraryUpdateId;
    if (!GuestCopyOut_nid_no_patch(numOfApplication, &zero, sizeof(zero))) return ErrorInvalidArgument;
    if (!GuestCopyOut_nid_no_patch(lastUpdateId, &updateId, sizeof(updateId))) return ErrorInvalidArgument;
    return 0;
}
int APS5_VABI sceContentSearchSearchApplication(const void* columnSet, std::uint32_t columnSetLength, const void* orderByConditions, std::uint32_t orderByConditionsLength, const void* aggregatedConditions, std::uint32_t aggregatedConditionsLength, std::uint32_t offset, std::uint32_t limit, std::int64_t* numOfApplications, void* infos, std::int64_t* lastUpdateId) {
    (void)offset;
    if (!g_initialized.load()) return ErrorNotInitialized;
    if ((columnSet == nullptr) != (columnSetLength == 0) || (orderByConditions == nullptr) != (orderByConditionsLength == 0) || (aggregatedConditions == nullptr) != (aggregatedConditionsLength == 0) || limit == 0) return ErrorInvalidArgument;
    if (limit > MaxSearchLimit) return ErrorLimitTooBig;
    if (numOfApplications == nullptr || infos == nullptr || lastUpdateId == nullptr) return ErrorInvalidArgument;
    const std::int64_t zero = 0;
    if (!GuestCopyOut_nid_no_patch(numOfApplications, &zero, sizeof(zero))) return ErrorInvalidArgument;
    if (!GuestCopyOut_nid_no_patch(lastUpdateId, &zero, sizeof(zero))) return ErrorInvalidArgument;
    int userId = 0;
    const int userResult = sceUserServiceGetInitialUser(&userId);
    if (userResult < 0) return userResult;
    const auto sdkVersion = ApplicationCompiledSdkVersion();
    return sdkVersion < DirectServiceErrorSdk ? ErrorLegacyServiceUnavailable : ErrorServiceUnavailable;
}

}

extern "C" {

int APS5_VABI libSceContentSearchUnknown_Np8cEpyDFRE_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("Np8cEpyDFRE", libSceContentSearchUnknown_Np8cEpyDFRE_nid_no_patch);

int APS5_VABI libSceContentSearchUnknown_X9e_plus_hZfue0U_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("X9e+hZfue0U", libSceContentSearchUnknown_X9e_plus_hZfue0U_nid_no_patch);

}
