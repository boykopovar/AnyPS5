/* Iostream category message derived from Microsoft STL stl/inc/system_error (7581ffdf333eb8d85f5daf254687a0cc332f9336)
 * https://github.com/microsoft/STL/blob/7581ffdf333eb8d85f5daf254687a0cc332f9336/stl/inc/system_error */
/* Copyright (c) Microsoft Corporation.
 * SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception */
#include "LibcxxRegexErrorMessage.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/exceptions/Runtime.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include <atomic>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <limits>
#include <regex>
#include <stdexcept>
#include <string>

namespace LibcException {
struct FutureErrorVtable {
    std::ptrdiff_t offset;
    const TypeRecord* type;
    void (APS5_VABI *destroy)(FutureErrorObject*);
    void (APS5_VABI *deleteObject)(FutureErrorObject*);
    const char* (APS5_VABI *what)(const FutureErrorObject*);
    void (APS5_VABI *doraise)(const FutureErrorObject*);
};
static_assert(sizeof(ClassTypeRecord) == 0x10);
static_assert(sizeof(FutureErrorVtable) == 0x30);
struct Message {
    std::size_t length;
    std::size_t capacity;
    std::atomic<std::ptrdiff_t> references;
};

std::string ErrorCodeMessage(const ErrorCode& code);

void DestroyType(TypeRecord*) {}
void DeleteType(TypeRecord* type) { std::free(type); }
bool NotPointer(const TypeRecord*) { return false; }
bool TypeCatch(const TypeRecord* self, const TypeRecord* thrown, void** object, unsigned) {
    return Match(reinterpret_cast<const std::type_info*>(self), reinterpret_cast<const std::type_info*>(thrown), *object);
}
bool TypeUpcast(const TypeRecord* self, const TypeRecord* base, void** object) {
    Search search {reinterpret_cast<const std::type_info*>(base)};
    Bases(reinterpret_cast<const std::type_info*>(self), *object, search);
    if (search.count != 1) return false;
    *object = search.found; return true;
}

const TypeRecord ClassCategory {nullptr, "N10__cxxabiv117__class_type_infoE", nullptr};
const TypeRecord SingleCategory {nullptr, "N10__cxxabiv120__si_class_type_infoE", nullptr};
const void* const ClassTypeVtable[] {
    nullptr, &ClassCategory,
    reinterpret_cast<const void*>(DestroyType), reinterpret_cast<const void*>(DeleteType),
    reinterpret_cast<const void*>(NotPointer), reinterpret_cast<const void*>(NotPointer),
    reinterpret_cast<const void*>(TypeCatch), reinterpret_cast<const void*>(TypeUpcast)
};
const void* const SingleTypeVtable[] {
    nullptr, &SingleCategory,
    reinterpret_cast<const void*>(DestroyType), reinterpret_cast<const void*>(DeleteType),
    reinterpret_cast<const void*>(NotPointer), reinterpret_cast<const void*>(NotPointer),
    reinterpret_cast<const void*>(TypeCatch), reinterpret_cast<const void*>(TypeUpcast)
};

const char* CopyMessage(const char* message) {
    if (!message) message = "";
    auto size = std::strlen(message);
    if (size > std::numeric_limits<std::size_t>::max() - sizeof(Message) - 1) Terminate();
    void* storage = std::malloc(sizeof(Message) + size + 1);
    if (!storage) Terminate();
    auto* header = new (storage) Message {size, size, 0};
    char* result = reinterpret_cast<char*>(header + 1);
    std::memcpy(result, message, size + 1);
    return result;
}
void RetainMessage(const char* message) {
    if (message) (reinterpret_cast<Message*>(const_cast<char*>(message)) - 1)->references.fetch_add(1, std::memory_order_relaxed);
}
void ReleaseMessage(const char* message) {
    if (!message) return;
    auto* header = reinterpret_cast<Message*>(const_cast<char*>(message)) - 1;
    if (header->references.fetch_sub(1, std::memory_order_acq_rel) == 0) {
        header->~Message(); std::free(header);
    }
}
struct PendingMessage {
    const char* text;
    explicit PendingMessage(const char* source) : text(CopyMessage(source)) {}
    ~PendingMessage() { ReleaseMessage(text); }
    PendingMessage(const PendingMessage&) = delete;
    PendingMessage& operator=(const PendingMessage&) = delete;
    const char* keep() {
        const char* result = text;
        text = nullptr;
        return result;
    }
};
void DestroyPlain(ExceptionObject*) {}
void DeletePlain(ExceptionObject* object) { _ZdlPv_nid_postfix(object); }
void DestroyMessage(ExceptionObject* object) { ReleaseMessage(object->message); object->message = nullptr; }
static void APS5_VABI DestroyGuestMessage_nid_no_patch(void* object) {
    DestroyMessage(static_cast<ExceptionObject*>(object));
}
void DeleteMessage(ExceptionObject* object) { DestroyMessage(object); _ZdlPv_nid_postfix(object); }
const char* PlainWhat(const ExceptionObject* object) {
    const void* vtable = nullptr;
    std::memcpy(&vtable, object, sizeof(vtable));
    auto* table = static_cast<const ExceptionVtable*>(vtable);
    auto* complete = reinterpret_cast<const ExceptionVtable*>(reinterpret_cast<const unsigned char*>(table) - offsetof(ExceptionVtable, destroy));
    const char* name = complete->type->name;
    if (std::strcmp(name, "St9exception") == 0) return "std::exception";
    if (std::strcmp(name, "St8bad_cast") == 0) return "std::bad_cast";
    if (std::strcmp(name, "St10bad_typeid") == 0) return "std::bad_typeid";
    if (std::strcmp(name, "St13bad_exception") == 0) return "bad exception";
    if (std::strcmp(name, "St9bad_alloc") == 0) return "bad allocation";
    if (std::strcmp(name, "St20bad_array_new_length") == 0) return "bad allocation";
    if (std::strcmp(name, "St17bad_function_call") == 0) return "bad function call";
    if (std::strcmp(name, "St12bad_weak_ptr") == 0 || std::strcmp(name, "NSt3__112bad_weak_ptrE") == 0) return "bad_weak_ptr";
    if (std::strcmp(name, "St18bad_variant_access") == 0) return "bad_variant_access";
    if (std::strcmp(name, "St19bad_optional_access") == 0) return "bad_optional_access";
    return name;
}
const char* MessageWhat(const ExceptionObject* object) { return object->message ? object->message : ""; }
static void APS5_VABI GuestDestroyPlain_nid_no_patch(ExceptionObject* object) { DestroyPlain(object); }
static void APS5_VABI GuestDeletePlain_nid_no_patch(ExceptionObject* object) { DeletePlain(object); }
static const char* APS5_VABI GuestPlainWhat_nid_no_patch(const ExceptionObject* object) { return PlainWhat(object); }
static void APS5_VABI GuestDestroyMessage_nid_no_patch(ExceptionObject* object) { DestroyMessage(object); }
static void APS5_VABI GuestDeleteMessage_nid_no_patch(ExceptionObject* object) { DeleteMessage(object); }
static const char* APS5_VABI GuestMessageWhat_nid_no_patch(const ExceptionObject* object) { return MessageWhat(object); }
void Construct(ExceptionObject* object, const ExceptionVtable& table, const char* message) {
    object->vtable = &table.destroy;
    object->message = CopyMessage(message);
}
void Copy(ExceptionObject* object, const ExceptionObject* source, const ExceptionVtable& table) {
    object->vtable = &table.destroy;
    object->message = source->message;
    RetainMessage(object->message);
}
void LoadGuestBytes(void* destination, const void* source, std::size_t bytes, const char* function) {
    const int savedErrno = errno;
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(source, bytes);
    const bool loaded = GuestCopyIn_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    if (!loaded) GuestFault_nid_no_patch(function);
}
void StoreGuestBytes(void* destination, const void* source, std::size_t bytes, const char* function) {
    const int savedErrno = errno;
    const bool writable = GuestWritable_nid_no_patch(destination, bytes);
    const bool stored = writable && GuestCopyOut_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    if (!stored) GuestFault_nid_no_patch(function);
}
void StoreExceptionVtable(ExceptionObject* self, const void* vtable, const char* function) {
    StoreGuestBytes(self, &vtable, sizeof(vtable), function);
}
std::string ReadGuestMessage(const char* message, const char* function) {
    std::string text;
    constexpr std::size_t PageBytes = 4096;
    char chunk[PageBytes];
    const int savedErrno = errno;
    for (std::size_t index = 0;;) {
        const auto address = reinterpret_cast<std::uintptr_t>(message) + index;
        if (address < reinterpret_cast<std::uintptr_t>(message)) {
            errno = savedErrno;
            GuestFault_nid_no_patch(function);
        }
        std::size_t count = PageBytes - address % PageBytes;
        if (count == 0) count = 1;
        GuestArena::GuestArenaPrepareHostRead_nid_no_patch(message + index, count);
        if (!GuestCopyIn_nid_no_patch(chunk, message + index, count)) {
            errno = savedErrno;
            GuestFault_nid_no_patch(function);
        }
        for (std::size_t offset = 0; offset < count; ++offset) {
            if (chunk[offset] == 0) {
                errno = savedErrno;
                return text;
            }
            text.push_back(chunk[offset]);
        }
        index += count;
    }
}
void ConstructChecked(ExceptionObject* self, const ExceptionVtable& table, const char* message, const char* function) {
    const char* hostMessage = "";
    std::string copied;
    if (message != nullptr) {
        copied = ReadGuestMessage(message, function);
        hostMessage = copied.c_str();
    }
    ExceptionObject built {};
    built.vtable = &table.destroy;
    PendingMessage owned(hostMessage);
    built.message = owned.text;
    const int savedErrno = errno;
    const bool writable = GuestWritable_nid_no_patch(self, sizeof(built));
    const bool stored = writable && GuestCopyOut_nid_no_patch(self, &built, sizeof(built));
    errno = savedErrno;
    if (!stored) GuestFault_nid_no_patch(function);
    owned.keep();
}
void CopyChecked(ExceptionObject* self, const ExceptionObject* source, const ExceptionVtable& table, const char* function) {
    ExceptionObject copied {};
    LoadGuestBytes(&copied, source, sizeof(copied), function);
    ExceptionObject built {};
    built.vtable = &table.destroy;
    built.message = copied.message;
    StoreGuestBytes(self, &built, sizeof(built), function);
    RetainMessage(built.message);
}
ExceptionObject* Assign(ExceptionObject* object, const ExceptionObject* source) {
    if (object != source) { RetainMessage(source->message); ReleaseMessage(object->message); object->message = source->message; }
    return object;
}
[[noreturn]] void ThrowMessage(const ExceptionVtable& table, const char* message) {
    auto* object = static_cast<ExceptionObject*>(__cxa_allocate_exception_nid_postfix(sizeof(ExceptionObject)));
    Construct(object, table, message);
    __cxa_throw_nid_postfix(object, reinterpret_cast<std::type_info*>(const_cast<TypeRecord*>(table.type)),
        reinterpret_cast<decltype(Header::destructor)>(DestroyGuestMessage_nid_no_patch));
}
[[noreturn]] void ThrowPlain(const ExceptionVtable& table) {
    void* object = __cxa_allocate_exception_nid_postfix(sizeof(void*));
    const void* vtable = &table.destroy;
    std::memcpy(object, &vtable, sizeof(vtable));
    __cxa_throw_nid_postfix(object, reinterpret_cast<std::type_info*>(const_cast<TypeRecord*>(table.type)), [](void* p) { DestroyPlain(static_cast<ExceptionObject*>(p)); });
}

static_assert(sizeof(ErrorCode) == 16 && offsetof(ErrorCode, value) == 4 && offsetof(ErrorCode, category) == 8);
static_assert(sizeof(SystemErrorObject) == 32 && offsetof(SystemErrorObject, code) == 16);
static_assert(sizeof(FutureErrorObject) == 0x40 && offsetof(FutureErrorObject, message) == 0x8 && offsetof(FutureErrorObject, code) == 0x30);
struct CppError { int value; const char* message; };

static const char* GenericErrorMessage(int value) {
    static constexpr CppError errors[] {
        {1, "operation not permitted"},
        {2, "no such file or directory"},
        {3, "no such process"},
        {4, "interrupted"},
        {5, "io error"},
        {6, "no such device or address"},
        {7, "argument list too long"},
        {8, "executable format error"},
        {9, "bad file descriptor"},
        {10, "no child process"},
        {11, "resource deadlock would occur"},
        {12, "not enough memory"},
        {13, "permission denied"},
        {14, "bad address"},
        {16, "device or resource busy"},
        {17, "file exists"},
        {18, "cross device link"},
        {19, "no such device"},
        {20, "not a directory"},
        {21, "is a directory"},
        {22, "invalid argument"},
        {23, "too many files open in system"},
        {24, "too many files open"},
        {25, "inappropriate io control operation"},
        {26, "text file busy"},
        {27, "file too large"},
        {28, "no space on device"},
        {29, "invalid seek"},
        {30, "read only file system"},
        {31, "too many links"},
        {32, "broken pipe"},
        {33, "argument out of domain"},
        {34, "result out of range"},
        {35, "operation would block"},
        {36, "operation in progress"},
        {37, "connection already in progress"},
        {38, "not a socket"},
        {39, "destination address required"},
        {40, "message size"},
        {41, "wrong protocol type"},
        {42, "no protocol option"},
        {43, "protocol not supported"},
        {45, "not supported"},
        {47, "address family not supported"},
        {48, "address in use"},
        {49, "address not available"},
        {50, "network down"},
        {51, "network unreachable"},
        {52, "network reset"},
        {53, "connection aborted"},
        {54, "connection reset"},
        {55, "no buffer space"},
        {56, "already connected"},
        {57, "not connected"},
        {60, "timed out"},
        {61, "connection refused"},
        {62, "too many symbolic link levels"},
        {63, "filename too long"},
        {65, "host unreachable"},
        {66, "directory not empty"},
        {77, "no lock available"},
        {78, "function not supported"},
        {82, "identifier removed"},
        {83, "no message"},
        {84, "value too large"},
        {85, "operation canceled"},
        {86, "illegal byte sequence"},
        {89, "bad message"},
        {91, "no link"},
        {92, "protocol error"},
        {95, "state not recoverable"},
        {96, "owner dead"}
    };
    for (const auto& error : errors)
        if (error.value == value) return error.message;
    return nullptr;
}

static const char* SceV2SyserrorMessage(int value) {
    static constexpr CppError entries[] {
        {0, "success"},
        {47, "address family not supported"},
        {48, "address in use"},
        {49, "address not available"},
        {56, "already connected"},
        {7, "argument list too long"},
        {33, "argument out of domain"},
        {14, "bad address"},
        {9, "bad file descriptor"},
        {89, "bad message"},
        {32, "broken pipe"},
        {53, "connection aborted"},
        {37, "connection already in progress"},
        {61, "connection refused"},
        {54, "connection reset"},
        {18, "cross device link"},
        {39, "destination address required"},
        {16, "device or resource busy"},
        {66, "directory not empty"},
        {8, "executable format error"},
        {17, "file exists"},
        {27, "file too large"},
        {63, "filename too long"},
        {78, "function not supported"},
        {65, "host unreachable"},
        {82, "identifier removed"},
        {86, "illegal byte sequence"},
        {25, "inappropriate io control operation"},
        {4, "interrupted"},
        {22, "invalid argument"},
        {29, "invalid seek"},
        {5, "io error"},
        {21, "is a directory"},
        {40, "message size"},
        {50, "network down"},
        {52, "network reset"},
        {51, "network unreachable"},
        {55, "no buffer space"},
        {10, "no child process"},
        {91, "no link"},
        {77, "no lock available"},
        {1040, "no message available"},
        {83, "no message"},
        {42, "no protocol option"},
        {28, "no space on device"},
        {1050, "no stream resources"},
        {6, "no such device or address"},
        {19, "no such device"},
        {2, "no such file or directory"},
        {3, "no such process"},
        {20, "not a directory"},
        {38, "not a socket"},
        {1051, "not a stream"},
        {57, "not connected"},
        {12, "not enough memory"},
        {45, "not supported"},
        {85, "operation canceled"},
        {36, "operation in progress"},
        {1, "operation not permitted"},
        {45, "operation not supported"},
        {35, "operation would block"},
        {108, "owner dead"},
        {13, "permission denied"},
        {92, "protocol error"},
        {43, "protocol not supported"},
        {30, "read only file system"},
        {11, "resource deadlock would occur"},
        {35, "resource unavailable try again"},
        {34, "result out of range"},
        {107, "state not recoverable"},
        {1074, "stream timeout"},
        {26, "text file busy"},
        {60, "timed out"},
        {23, "too many files open in system"},
        {24, "too many files open"},
        {31, "too many links"},
        {62, "too many symbolic link levels"},
        {84, "value too large"},
        {41, "wrong protocol type"}
    };
    for (const auto& entry : entries)
        if (entry.value == value) return entry.message;
    return nullptr;
}

const TypeRecord ErrorCategoryType {ClassTypeVtable + 2, "St14error_category", nullptr};
const TypeRecord GenericCategoryType {SingleTypeVtable + 2, "St23_Generic_error_category", &ErrorCategoryType};
const TypeRecord SystemCategoryType {SingleTypeVtable + 2, "St22_System_error_category", &ErrorCategoryType};
const TypeRecord IostreamCategoryType {SingleTypeVtable + 2, "St24_Iostream_error_category", &GenericCategoryType};
static void APS5_VABI CategoryDestroy_nid_no_patch(CategoryObject*) {}
static void APS5_VABI CategoryDelete_nid_no_patch(CategoryObject*) {
    throw std::invalid_argument("std::error_category: the category singleton is not heap allocated");
}
static const char* APS5_VABI GenericCategoryName_nid_no_patch(const CategoryObject*) { return "generic"; }
static const char* APS5_VABI SystemCategoryName_nid_no_patch(const CategoryObject*) { return "system"; }
static GuestLocale::String* FillMessage(GuestLocale::String* result, const char* message) {
    if (!result) throw std::invalid_argument("std::error_category::message: null result");
    const auto length = std::strlen(message);
    const auto capacity = length | std::size_t{15};
    char* storage = length <= 15 ? result->buffer : static_cast<char*>(_Znwm_nid_postfix(capacity + 1));
    std::memcpy(storage, message, length + 1);
    result->reserved = 0;
    if (length > 15) result->pointer = storage;
    result->size = length;
    result->capacity = capacity;
    return result;
}
static const char* FutureErrorMessage(int value) {
    static constexpr const char* messages[] {"broken promise", "future already retrieved", "promise already satisfied", "no state"};
    if (value < 1 || value > 4) return nullptr;
    return messages[value - 1];
}
static GuestLocale::String* APS5_VABI CategoryMessage_nid_no_patch(GuestLocale::String* result, const CategoryObject*, int value) {
    const char* message = GenericErrorMessage(value);
    if (!message) message = "unknown error";
    return FillMessage(result, message);
}
static const char* APS5_VABI IostreamCategoryName_nid_no_patch(const CategoryObject*) { return "iostream"; }
static GuestLocale::String* APS5_VABI IostreamCategoryMessage_nid_no_patch(GuestLocale::String* result, const CategoryObject* self, int value) {
    constexpr int IostreamStreamError = 1;
    if (value == IostreamStreamError) return FillMessage(result, "iostream stream error");
    return CategoryMessage_nid_no_patch(result, self, value);
}
static GuestLocale::String* APS5_VABI FutureCategoryMessage_nid_no_patch(GuestLocale::String* result, const CategoryObject*, int value) {
    const char* message = FutureErrorMessage(value);
    if (!message) message = GenericErrorMessage(value);
    if (!message) message = "unknown error";
    return FillMessage(result, message);
}
static const char* APS5_VABI FutureCategoryName_nid_no_patch(const CategoryObject*) { return "future"; }
static ErrorCode APS5_VABI CategoryCondition_nid_no_patch(const CategoryObject* self, int value) { return {0, value, self}; }
static bool APS5_VABI CategoryEquivalentCondition_nid_no_patch(const CategoryObject* self, int value, const ErrorCode* condition) {
    using Condition = ErrorCode (APS5_VABI *)(const CategoryObject*, int);
    const auto mapped = reinterpret_cast<Condition>(const_cast<void*>(static_cast<const void* const*>(self->vtable)[4]))(self, value);
    return condition->category == mapped.category && condition->value == mapped.value;
}
static bool APS5_VABI CategoryEquivalentCode_nid_no_patch(const CategoryObject* self, const ErrorCode* code, int value) {
    return code->category == self && code->value == value;
}
const void* const GenericCategoryVtable[] {
    nullptr, &GenericCategoryType,
    reinterpret_cast<const void*>(CategoryDestroy_nid_no_patch), reinterpret_cast<const void*>(CategoryDelete_nid_no_patch),
    reinterpret_cast<const void*>(GenericCategoryName_nid_no_patch), reinterpret_cast<const void*>(CategoryMessage_nid_no_patch),
    reinterpret_cast<const void*>(CategoryCondition_nid_no_patch),
    reinterpret_cast<const void*>(CategoryEquivalentCondition_nid_no_patch),
    reinterpret_cast<const void*>(CategoryEquivalentCode_nid_no_patch)
};
const CategoryObject GenericCategory {GenericCategoryVtable + 2};
const void* const IostreamCategoryVtable[] {
    nullptr, &IostreamCategoryType,
    reinterpret_cast<const void*>(CategoryDestroy_nid_no_patch), reinterpret_cast<const void*>(CategoryDelete_nid_no_patch),
    reinterpret_cast<const void*>(IostreamCategoryName_nid_no_patch), reinterpret_cast<const void*>(IostreamCategoryMessage_nid_no_patch),
    reinterpret_cast<const void*>(CategoryCondition_nid_no_patch),
    reinterpret_cast<const void*>(CategoryEquivalentCondition_nid_no_patch),
    reinterpret_cast<const void*>(CategoryEquivalentCode_nid_no_patch)
};
const CategoryObject IostreamCategory {IostreamCategoryVtable + 2};
static ErrorCode APS5_VABI SystemCategoryCondition_nid_no_patch(const CategoryObject* self, int value) {
    return {0, value, GenericErrorMessage(value) ? &GenericCategory : self};
}
const void* const SystemCategoryVtable[] {
    nullptr, &SystemCategoryType,
    reinterpret_cast<const void*>(CategoryDestroy_nid_no_patch), reinterpret_cast<const void*>(CategoryDelete_nid_no_patch),
    reinterpret_cast<const void*>(SystemCategoryName_nid_no_patch), reinterpret_cast<const void*>(CategoryMessage_nid_no_patch),
    reinterpret_cast<const void*>(SystemCategoryCondition_nid_no_patch),
    reinterpret_cast<const void*>(CategoryEquivalentCondition_nid_no_patch),
    reinterpret_cast<const void*>(CategoryEquivalentCode_nid_no_patch)
};
const CategoryObject SystemCategory {SystemCategoryVtable + 2};
[[noreturn]] void ThrowCppError(int code, const ExceptionVtable& table, bool valueFirst) {
    static constexpr CppError errors[] {
        {16, "device or resource busy"},
        {22, "invalid argument"},
        {3, "no such process"},
        {12, "not enough memory"},
        {1, "operation not permitted"},
        {11, "resource deadlock would occur"},
        {35, "resource unavailable try again"}
    };
    if (code < 0 || code >= static_cast<int>(std::size(errors)))
        throw std::out_of_range("_Throw_Cpp_error: " + std::to_string(code) + " is not a _Cpp_error code");
    const auto& error = errors[code];
    char message[128];
    std::snprintf(message, sizeof(message), "%s: %s", error.message, GenericErrorMessage(error.value));
    auto* object = static_cast<SystemErrorObject*>(__cxa_allocate_exception_nid_postfix(sizeof(SystemErrorObject)));
    Construct(&object->base, table, message);
    object->code = valueFirst ? ErrorCode {error.value, 0, &GenericCategory} : ErrorCode {0, error.value, &GenericCategory};
    __cxa_throw_nid_postfix(object, reinterpret_cast<std::type_info*>(const_cast<TypeRecord*>(table.type)),
        reinterpret_cast<decltype(Header::destructor)>(DestroyGuestMessage_nid_no_patch));
}
static std::atomic<LibcRaiseHandler> RaiseHandler {nullptr};
}

extern "C" {
LibcRaiseHandler APS5_VABI LibcExchangeRaiseHandler_nid_no_patch(LibcRaiseHandler handler) {
    return LibcException::RaiseHandler.exchange(handler);
}
const char* APS5_VABI _ZSt13_Syserror_mapi_nid_postfix(int value) {
    return LibcException::GenericErrorMessage(value);
}
const LibcException::CategoryObject* APS5_VABI _ZSt16generic_categoryv_nid_no_patch() {
    return &LibcException::GenericCategory;
}

const LibcException::CategoryObject* APS5_VABI _ZSt16generic_categoryv_nid_postfix() {
    return _ZSt16generic_categoryv_nid_no_patch();
}
const LibcException::CategoryObject* APS5_VABI _ZSt15system_categoryv_nid_postfix() {
    return &LibcException::SystemCategory;
}
const LibcException::CategoryObject* APS5_VABI IostreamCategory_nid_no_patch() {
    return &LibcException::IostreamCategory;
}
const LibcException::CategoryObject* APS5_VABI _ZSt17iostream_categoryv_nid_postfix() {
    return IostreamCategory_nid_no_patch();
}
GuestLocale::String* APS5_VABI _ZNKSt23_Generic_error_category7messageEi_nid_postfix(
    GuestLocale::String* result, const LibcException::CategoryObject* self, int value) {
    return LibcException::CategoryMessage_nid_no_patch(result, self, value);
}
LibcException::TypeRecord _ZTISt8ios_base_nid_postfix {LibcException::ClassTypeVtable + 2, "St8ios_base", nullptr};
LibcException::TypeRecord _ZTISt9exception_nid_postfix {LibcException::ClassTypeVtable + 2, "St9exception", nullptr};
LibcException::ExceptionVtable _ZTVSt9exception_nid_postfix {0, &_ZTISt9exception_nid_postfix, LibcException::GuestDestroyPlain_nid_no_patch, LibcException::GuestDeletePlain_nid_no_patch, LibcException::GuestPlainWhat_nid_no_patch};
void APS5_VABI _ZNSt9exceptionD1Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::DestroyPlain(self); }
void APS5_VABI _ZNSt9exceptionD2Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::DestroyPlain(self); }
void APS5_VABI _ZNSt9exceptionD0Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::DeletePlain(self); }
const char* APS5_VABI _ZNKSt9exception4whatEv_nid_postfix(const LibcException::ExceptionObject* self) { return LibcException::PlainWhat(self); }
[[noreturn]] void APS5_VABI _ZNKSt9exception8_DoraiseEv_nid_no_patch(const LibcException::ExceptionObject* self) {
    if (!self) throw std::invalid_argument("exception object is null");
    LibcException::ThrowPlain(_ZTVSt9exception_nid_postfix);
}

[[noreturn]] void APS5_VABI _ZNKSt9exception8_DoraiseEv_nid_postfix(const LibcException::ExceptionObject* self) {
    _ZNKSt9exception8_DoraiseEv_nid_no_patch(self);
}

[[noreturn]] void APS5_VABI _ZNKSt9exception6_RaiseEv_nid_no_patch(const LibcException::ExceptionObject* self) {
    if (!self) throw std::invalid_argument("exception object is null");
    if (const auto handler = LibcException::RaiseHandler.load()) handler(*self);
    LibcException::ThrowPlain(_ZTVSt9exception_nid_postfix);
}

[[noreturn]] void APS5_VABI _ZNKSt9exception6_RaiseEv_nid_postfix(const LibcException::ExceptionObject* self) {
    _ZNKSt9exception6_RaiseEv_nid_no_patch(self);
}
void APS5_VABI _ZNSt9exceptionC1Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::StoreExceptionVtable(self, &_ZTVSt9exception_nid_postfix.destroy, __func__); }
void APS5_VABI _ZNSt9exceptionC2Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::StoreExceptionVtable(self, &_ZTVSt9exception_nid_postfix.destroy, __func__); }

LibcException::TypeRecord _ZTISt8bad_cast_nid_postfix {LibcException::SingleTypeVtable + 2, "St8bad_cast", &_ZTISt9exception_nid_postfix};
LibcException::ExceptionVtable _ZTVSt8bad_cast_nid_postfix {0, &_ZTISt8bad_cast_nid_postfix, LibcException::GuestDestroyPlain_nid_no_patch, LibcException::GuestDeletePlain_nid_no_patch, LibcException::GuestPlainWhat_nid_no_patch};
void APS5_VABI _ZNSt8bad_castD1Ev_nid_no_patch(LibcException::ExceptionObject* self) { LibcException::DestroyPlain(self); }

void APS5_VABI _ZNSt8bad_castD1Ev_nid_postfix(LibcException::ExceptionObject* self) {
    _ZNSt8bad_castD1Ev_nid_no_patch(self);
}
void APS5_VABI _ZNSt8bad_castD2Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::DestroyPlain(self); }
void APS5_VABI _ZNSt8bad_castD0Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::DeletePlain(self); }
const char* APS5_VABI _ZNKSt8bad_cast4whatEv_nid_postfix(const LibcException::ExceptionObject* self) { return LibcException::PlainWhat(self); }
void APS5_VABI _ZNSt8bad_castC1Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::StoreExceptionVtable(self, &_ZTVSt8bad_cast_nid_postfix.destroy, __func__); }
void APS5_VABI _ZNSt8bad_castC2Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::StoreExceptionVtable(self, &_ZTVSt8bad_cast_nid_postfix.destroy, __func__); }
[[noreturn]] void APS5_VABI _ZNKSt8bad_cast8_DoraiseEv_nid_postfix(const LibcException::ExceptionObject* self) {
    if (!self) throw std::invalid_argument("exception object is null");
    LibcException::ThrowPlain(_ZTVSt8bad_cast_nid_postfix);
}

LibcException::TypeRecord _ZTISt10bad_typeid_nid_postfix {LibcException::SingleTypeVtable + 2, "St10bad_typeid", &_ZTISt9exception_nid_postfix};
LibcException::ExceptionVtable _ZTVSt10bad_typeid_nid_postfix {0, &_ZTISt10bad_typeid_nid_postfix, LibcException::GuestDestroyPlain_nid_no_patch, LibcException::GuestDeletePlain_nid_no_patch, LibcException::GuestPlainWhat_nid_no_patch};
void APS5_VABI _ZNSt10bad_typeidD1Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::DestroyPlain(self); }
void APS5_VABI _ZNSt10bad_typeidD2Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::DestroyPlain(self); }
void APS5_VABI _ZNSt10bad_typeidD0Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::DeletePlain(self); }
const char* APS5_VABI _ZNKSt10bad_typeid4whatEv_nid_postfix(const LibcException::ExceptionObject* self) { return LibcException::PlainWhat(self); }
void APS5_VABI _ZNSt10bad_typeidC1Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::StoreExceptionVtable(self, &_ZTVSt10bad_typeid_nid_postfix.destroy, __func__); }
void APS5_VABI _ZNSt10bad_typeidC2Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::StoreExceptionVtable(self, &_ZTVSt10bad_typeid_nid_postfix.destroy, __func__); }

LibcException::TypeRecord _ZTISt9bad_alloc_nid_postfix {LibcException::SingleTypeVtable + 2, "St9bad_alloc", &_ZTISt9exception_nid_postfix};
LibcException::ExceptionVtable _ZTVSt9bad_alloc_nid_postfix {0, &_ZTISt9bad_alloc_nid_postfix, LibcException::GuestDestroyPlain_nid_no_patch, LibcException::GuestDeletePlain_nid_no_patch, LibcException::GuestPlainWhat_nid_no_patch};
void APS5_VABI _ZNSt9bad_allocD1Ev_nid_no_patch(LibcException::ExceptionObject* self) { LibcException::DestroyPlain(self); }

void APS5_VABI _ZNSt9bad_allocD1Ev_nid_postfix(LibcException::ExceptionObject* self) {
    _ZNSt9bad_allocD1Ev_nid_no_patch(self);
}
void APS5_VABI _ZNSt9bad_allocD2Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::DestroyPlain(self); }
void APS5_VABI _ZNSt9bad_allocD0Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::DeletePlain(self); }
const char* APS5_VABI _ZNKSt9bad_alloc4whatEv_nid_postfix(const LibcException::ExceptionObject* self) { return LibcException::PlainWhat(self); }
void APS5_VABI _ZNSt9bad_allocC1Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::StoreExceptionVtable(self, &_ZTVSt9bad_alloc_nid_postfix.destroy, __func__); }
void APS5_VABI _ZNSt9bad_allocC2Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::StoreExceptionVtable(self, &_ZTVSt9bad_alloc_nid_postfix.destroy, __func__); }
[[noreturn]] void APS5_VABI _ZNKSt9bad_alloc8_DoraiseEv_nid_postfix(const LibcException::ExceptionObject* self) {
    if (!self) throw std::invalid_argument("exception object is null");
    LibcException::ThrowPlain(_ZTVSt9bad_alloc_nid_postfix);
}

LibcException::TypeRecord _ZTISt20bad_array_new_length_nid_postfix {LibcException::SingleTypeVtable + 2, "St20bad_array_new_length", &_ZTISt9bad_alloc_nid_postfix};
LibcException::ExceptionVtable _ZTVSt20bad_array_new_length_nid_postfix {0, &_ZTISt20bad_array_new_length_nid_postfix, LibcException::GuestDestroyPlain_nid_no_patch, LibcException::GuestDeletePlain_nid_no_patch, LibcException::GuestPlainWhat_nid_no_patch};
void APS5_VABI _ZNSt20bad_array_new_lengthD1Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::DestroyPlain(self); }
void APS5_VABI _ZNSt20bad_array_new_lengthD2Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::DestroyPlain(self); }
void APS5_VABI _ZNSt20bad_array_new_lengthD0Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::DeletePlain(self); }
const char* APS5_VABI _ZNKSt20bad_array_new_length4whatEv_nid_postfix(const LibcException::ExceptionObject* self) { return LibcException::PlainWhat(self); }
void APS5_VABI _ZNSt20bad_array_new_lengthC1Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::StoreExceptionVtable(self, &_ZTVSt20bad_array_new_length_nid_postfix.destroy, __func__); }
void APS5_VABI _ZNSt20bad_array_new_lengthC2Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::StoreExceptionVtable(self, &_ZTVSt20bad_array_new_length_nid_postfix.destroy, __func__); }

static const LibcException::TypeRecord BadExceptionType {LibcException::SingleTypeVtable + 2, "St13bad_exception", &_ZTISt9exception_nid_postfix};
static const LibcException::ExceptionVtable BadExceptionTable {0, &BadExceptionType, LibcException::GuestDestroyPlain_nid_no_patch, LibcException::GuestDeletePlain_nid_no_patch, LibcException::GuestPlainWhat_nid_no_patch};

LibcException::TypeRecord _ZTISt17bad_function_call_nid_postfix {LibcException::SingleTypeVtable + 2, "St17bad_function_call", &_ZTISt9exception_nid_postfix};
LibcException::ExceptionVtable _ZTVSt17bad_function_call_nid_postfix {0, &_ZTISt17bad_function_call_nid_postfix, LibcException::GuestDestroyPlain_nid_no_patch, LibcException::GuestDeletePlain_nid_no_patch, LibcException::GuestPlainWhat_nid_no_patch};
void APS5_VABI _ZNSt17bad_function_callD1Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::DestroyPlain(self); }
void APS5_VABI _ZNSt17bad_function_callD2Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::DestroyPlain(self); }
void APS5_VABI _ZNSt17bad_function_callD0Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::DeletePlain(self); }
const char* APS5_VABI _ZNKSt17bad_function_call4whatEv_nid_postfix(const LibcException::ExceptionObject* self) { return LibcException::PlainWhat(self); }
void APS5_VABI _ZNSt17bad_function_callC1Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::StoreExceptionVtable(self, &_ZTVSt17bad_function_call_nid_postfix.destroy, __func__); }
void APS5_VABI _ZNSt17bad_function_callC2Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::StoreExceptionVtable(self, &_ZTVSt17bad_function_call_nid_postfix.destroy, __func__); }

LibcException::TypeRecord _ZTISt12bad_weak_ptr_nid_postfix {LibcException::SingleTypeVtable + 2, "St12bad_weak_ptr", &_ZTISt9exception_nid_postfix};
LibcException::ExceptionVtable _ZTVSt12bad_weak_ptr_nid_postfix {0, &_ZTISt12bad_weak_ptr_nid_postfix, LibcException::GuestDestroyPlain_nid_no_patch, LibcException::GuestDeletePlain_nid_no_patch, LibcException::GuestPlainWhat_nid_no_patch};
void APS5_VABI _ZNSt12bad_weak_ptrD1Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::DestroyPlain(self); }
void APS5_VABI _ZNSt12bad_weak_ptrD2Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::DestroyPlain(self); }
void APS5_VABI _ZNSt12bad_weak_ptrD0Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::DeletePlain(self); }
const char* APS5_VABI _ZNKSt12bad_weak_ptr4whatEv_nid_postfix(const LibcException::ExceptionObject* self) { return LibcException::PlainWhat(self); }

void APS5_VABI _ZNSt3__112bad_weak_ptrD1Ev_nid_postfix(LibcException::ExceptionObject* self) noexcept {
    LibcException::DestroyPlain(self);
}

extern constinit const LibcException::TypeRecord _ZTINSt3__112bad_weak_ptrE_nid_postfix {
    LibcException::SingleTypeVtable + 2, "NSt3__112bad_weak_ptrE", &_ZTISt9exception_nid_postfix,
};
extern constinit const LibcException::ExceptionVtable _ZTVNSt3__112bad_weak_ptrE_nid_postfix {
    0, &_ZTINSt3__112bad_weak_ptrE_nid_postfix, _ZNSt3__112bad_weak_ptrD1Ev_nid_postfix,
    LibcException::GuestDeletePlain_nid_no_patch, LibcException::GuestPlainWhat_nid_no_patch,
};

LibcException::TypeRecord _ZTISt18bad_variant_access_nid_postfix {LibcException::SingleTypeVtable + 2, "St18bad_variant_access", &_ZTISt9exception_nid_postfix};
LibcException::ExceptionVtable _ZTVSt18bad_variant_access_nid_postfix {0, &_ZTISt18bad_variant_access_nid_postfix, LibcException::GuestDestroyPlain_nid_no_patch, LibcException::GuestDeletePlain_nid_no_patch, LibcException::GuestPlainWhat_nid_no_patch};

LibcException::TypeRecord _ZTISt19bad_optional_access_nid_postfix {LibcException::SingleTypeVtable + 2, "St19bad_optional_access", &_ZTISt9exception_nid_postfix};
LibcException::ExceptionVtable _ZTVSt19bad_optional_access_nid_postfix {0, &_ZTISt19bad_optional_access_nid_postfix, LibcException::GuestDestroyPlain_nid_no_patch, LibcException::GuestDeletePlain_nid_no_patch, LibcException::GuestPlainWhat_nid_no_patch};
void APS5_VABI _ZNSt19bad_optional_accessD1Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::DestroyPlain(self); }
void APS5_VABI _ZNSt19bad_optional_accessD2Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::DestroyPlain(self); }
void APS5_VABI _ZNSt19bad_optional_accessD0Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::DeletePlain(self); }
const char* APS5_VABI _ZNKSt19bad_optional_access4whatEv_nid_postfix(const LibcException::ExceptionObject* self) { return LibcException::PlainWhat(self); }
void APS5_VABI _ZNSt19bad_optional_accessC1Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::StoreExceptionVtable(self, &_ZTVSt19bad_optional_access_nid_postfix.destroy, __func__); }
void APS5_VABI _ZNSt19bad_optional_accessC2Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::StoreExceptionVtable(self, &_ZTVSt19bad_optional_access_nid_postfix.destroy, __func__); }

LibcException::TypeRecord _ZTISt11logic_error_nid_postfix {LibcException::SingleTypeVtable + 2, "St11logic_error", &_ZTISt9exception_nid_postfix};
LibcException::ExceptionVtable _ZTVSt11logic_error_nid_postfix {0, &_ZTISt11logic_error_nid_postfix, LibcException::GuestDestroyMessage_nid_no_patch, LibcException::GuestDeleteMessage_nid_no_patch, LibcException::GuestMessageWhat_nid_no_patch};
void APS5_VABI _ZNSt11logic_errorD1Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::DestroyMessage(self); }
void APS5_VABI _ZNSt11logic_errorD2Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::DestroyMessage(self); }
void APS5_VABI _ZNSt11logic_errorD0Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::DeleteMessage(self); }
const char* APS5_VABI _ZNKSt11logic_error4whatEv_nid_postfix(const LibcException::ExceptionObject* self) { return LibcException::MessageWhat(self); }
void APS5_VABI _ZNSt11logic_errorC1EPKc_nid_postfix(LibcException::ExceptionObject* self, const char* message) { LibcException::ConstructChecked(self, _ZTVSt11logic_error_nid_postfix, message, __func__); }
void APS5_VABI _ZNSt11logic_errorC2EPKc_nid_postfix(LibcException::ExceptionObject* self, const char* message) { LibcException::ConstructChecked(self, _ZTVSt11logic_error_nid_postfix, message, __func__); }
void APS5_VABI _ZNSt11logic_errorC1ERKS__nid_postfix(LibcException::ExceptionObject* self, const LibcException::ExceptionObject* source) { LibcException::CopyChecked(self, source, _ZTVSt11logic_error_nid_postfix, __func__); }
void APS5_VABI _ZNSt11logic_errorC2ERKS__nid_postfix(LibcException::ExceptionObject* self, const LibcException::ExceptionObject* source) { LibcException::CopyChecked(self, source, _ZTVSt11logic_error_nid_postfix, __func__); }
LibcException::ExceptionObject* APS5_VABI _ZNSt11logic_erroraSERKS__nid_postfix(LibcException::ExceptionObject* self, const LibcException::ExceptionObject* source) { return LibcException::Assign(self, source); }
[[noreturn]] void APS5_VABI _ZNKSt11logic_error8_DoraiseEv_nid_postfix(const LibcException::ExceptionObject* self) {
    if (!self) throw std::invalid_argument("exception object is null");
    LibcException::ThrowMessage(_ZTVSt11logic_error_nid_postfix, LibcException::MessageWhat(self));
}

LibcException::TypeRecord _ZTISt13runtime_error_nid_postfix {LibcException::SingleTypeVtable + 2, "St13runtime_error", &_ZTISt9exception_nid_postfix};
LibcException::ExceptionVtable _ZTVSt13runtime_error_nid_postfix {0, &_ZTISt13runtime_error_nid_postfix, LibcException::GuestDestroyMessage_nid_no_patch, LibcException::GuestDeleteMessage_nid_no_patch, LibcException::GuestMessageWhat_nid_no_patch};
void APS5_VABI _ZNSt13runtime_errorD1Ev_nid_no_patch(LibcException::ExceptionObject* self) { LibcException::DestroyMessage(self); }

void APS5_VABI _ZNSt13runtime_errorD1Ev_nid_postfix(LibcException::ExceptionObject* self) {
    _ZNSt13runtime_errorD1Ev_nid_no_patch(self);
}
void APS5_VABI _ZNSt13runtime_errorD2Ev_nid_no_patch(LibcException::ExceptionObject* self) { LibcException::DestroyMessage(self); }

void APS5_VABI _ZNSt13runtime_errorD2Ev_nid_postfix(LibcException::ExceptionObject* self) {
    _ZNSt13runtime_errorD2Ev_nid_no_patch(self);
}
void APS5_VABI _ZNSt13runtime_errorD0Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::DeleteMessage(self); }
const char* APS5_VABI _ZNKSt13runtime_error4whatEv_nid_postfix(const LibcException::ExceptionObject* self) { return LibcException::MessageWhat(self); }
void APS5_VABI _ZNSt13runtime_errorC1EPKc_nid_postfix(LibcException::ExceptionObject* self, const char* message) { LibcException::ConstructChecked(self, _ZTVSt13runtime_error_nid_postfix, message, __func__); }
void APS5_VABI _ZNSt13runtime_errorC2EPKc_nid_postfix(LibcException::ExceptionObject* self, const char* message) { LibcException::ConstructChecked(self, _ZTVSt13runtime_error_nid_postfix, message, __func__); }
void APS5_VABI _ZNSt13runtime_errorC1ERKS__nid_postfix(LibcException::ExceptionObject* self, const LibcException::ExceptionObject* source) { LibcException::CopyChecked(self, source, _ZTVSt13runtime_error_nid_postfix, __func__); }
void APS5_VABI _ZNSt13runtime_errorC2ERKS__nid_postfix(LibcException::ExceptionObject* self, const LibcException::ExceptionObject* source) { LibcException::CopyChecked(self, source, _ZTVSt13runtime_error_nid_postfix, __func__); }
LibcException::ExceptionObject* APS5_VABI _ZNSt13runtime_erroraSERKS__nid_postfix(LibcException::ExceptionObject* self, const LibcException::ExceptionObject* source) { return LibcException::Assign(self, source); }

LibcException::TypeRecord _ZTISt16invalid_argument_nid_postfix {LibcException::SingleTypeVtable + 2, "St16invalid_argument", &_ZTISt11logic_error_nid_postfix};
LibcException::ExceptionVtable _ZTVSt16invalid_argument_nid_postfix {0, &_ZTISt16invalid_argument_nid_postfix, LibcException::GuestDestroyMessage_nid_no_patch, LibcException::GuestDeleteMessage_nid_no_patch, LibcException::GuestMessageWhat_nid_no_patch};
void APS5_VABI _ZNSt16invalid_argumentD1Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::DestroyMessage(self); }
void APS5_VABI _ZNSt16invalid_argumentD2Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::DestroyMessage(self); }
void APS5_VABI _ZNSt16invalid_argumentD0Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::DeleteMessage(self); }
const char* APS5_VABI _ZNKSt16invalid_argument4whatEv_nid_postfix(const LibcException::ExceptionObject* self) { return LibcException::MessageWhat(self); }
void APS5_VABI _ZNSt16invalid_argumentC1EPKc_nid_postfix(LibcException::ExceptionObject* self, const char* message) { LibcException::Construct(self, _ZTVSt16invalid_argument_nid_postfix, message); }
void APS5_VABI _ZNSt16invalid_argumentC2EPKc_nid_postfix(LibcException::ExceptionObject* self, const char* message) { LibcException::Construct(self, _ZTVSt16invalid_argument_nid_postfix, message); }
void APS5_VABI _ZNSt16invalid_argumentC1ERKS__nid_postfix(LibcException::ExceptionObject* self, const LibcException::ExceptionObject* source) { LibcException::Copy(self, source, _ZTVSt16invalid_argument_nid_postfix); }
void APS5_VABI _ZNSt16invalid_argumentC2ERKS__nid_postfix(LibcException::ExceptionObject* self, const LibcException::ExceptionObject* source) { LibcException::Copy(self, source, _ZTVSt16invalid_argument_nid_postfix); }
LibcException::ExceptionObject* APS5_VABI _ZNSt16invalid_argumentaSERKS__nid_postfix(LibcException::ExceptionObject* self, const LibcException::ExceptionObject* source) { return LibcException::Assign(self, source); }

LibcException::TypeRecord _ZTISt12out_of_range_nid_postfix {LibcException::SingleTypeVtable + 2, "St12out_of_range", &_ZTISt11logic_error_nid_postfix};
LibcException::ExceptionVtable _ZTVSt12out_of_range_nid_postfix {0, &_ZTISt12out_of_range_nid_postfix, LibcException::GuestDestroyMessage_nid_no_patch, LibcException::GuestDeleteMessage_nid_no_patch, LibcException::GuestMessageWhat_nid_no_patch};
void APS5_VABI _ZNSt12out_of_rangeD1Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::DestroyMessage(self); }
void APS5_VABI _ZNSt12out_of_rangeD2Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::DestroyMessage(self); }
void APS5_VABI _ZNSt12out_of_rangeD0Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::DeleteMessage(self); }
const char* APS5_VABI _ZNKSt12out_of_range4whatEv_nid_postfix(const LibcException::ExceptionObject* self) { return LibcException::MessageWhat(self); }
void APS5_VABI _ZNSt12out_of_rangeC1EPKc_nid_postfix(LibcException::ExceptionObject* self, const char* message) { LibcException::Construct(self, _ZTVSt12out_of_range_nid_postfix, message); }
void APS5_VABI _ZNSt12out_of_rangeC2EPKc_nid_postfix(LibcException::ExceptionObject* self, const char* message) { LibcException::Construct(self, _ZTVSt12out_of_range_nid_postfix, message); }
void APS5_VABI _ZNSt12out_of_rangeC1ERKS__nid_postfix(LibcException::ExceptionObject* self, const LibcException::ExceptionObject* source) { LibcException::Copy(self, source, _ZTVSt12out_of_range_nid_postfix); }
void APS5_VABI _ZNSt12out_of_rangeC2ERKS__nid_postfix(LibcException::ExceptionObject* self, const LibcException::ExceptionObject* source) { LibcException::Copy(self, source, _ZTVSt12out_of_range_nid_postfix); }
LibcException::ExceptionObject* APS5_VABI _ZNSt12out_of_rangeaSERKS__nid_postfix(LibcException::ExceptionObject* self, const LibcException::ExceptionObject* source) { return LibcException::Assign(self, source); }

LibcException::TypeRecord _ZTISt12domain_error_nid_postfix {LibcException::SingleTypeVtable + 2, "St12domain_error", &_ZTISt11logic_error_nid_postfix};
LibcException::ExceptionVtable _ZTVSt12domain_error_nid_postfix {0, &_ZTISt12domain_error_nid_postfix, LibcException::GuestDestroyMessage_nid_no_patch, LibcException::GuestDeleteMessage_nid_no_patch, LibcException::GuestMessageWhat_nid_no_patch};
void APS5_VABI _ZNSt12domain_errorD1Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::DestroyMessage(self); }
void APS5_VABI _ZNSt12domain_errorD2Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::DestroyMessage(self); }
void APS5_VABI _ZNSt12domain_errorD0Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::DeleteMessage(self); }
const char* APS5_VABI _ZNKSt12domain_error4whatEv_nid_postfix(const LibcException::ExceptionObject* self) { return LibcException::MessageWhat(self); }
void APS5_VABI _ZNSt12domain_errorC1EPKc_nid_postfix(LibcException::ExceptionObject* self, const char* message) { LibcException::Construct(self, _ZTVSt12domain_error_nid_postfix, message); }
void APS5_VABI _ZNSt12domain_errorC2EPKc_nid_postfix(LibcException::ExceptionObject* self, const char* message) { LibcException::Construct(self, _ZTVSt12domain_error_nid_postfix, message); }
void APS5_VABI _ZNSt12domain_errorC1ERKS__nid_postfix(LibcException::ExceptionObject* self, const LibcException::ExceptionObject* source) { LibcException::Copy(self, source, _ZTVSt12domain_error_nid_postfix); }
void APS5_VABI _ZNSt12domain_errorC2ERKS__nid_postfix(LibcException::ExceptionObject* self, const LibcException::ExceptionObject* source) { LibcException::Copy(self, source, _ZTVSt12domain_error_nid_postfix); }
LibcException::ExceptionObject* APS5_VABI _ZNSt12domain_erroraSERKS__nid_postfix(LibcException::ExceptionObject* self, const LibcException::ExceptionObject* source) { return LibcException::Assign(self, source); }

LibcException::TypeRecord _ZTISt12length_error_nid_postfix {LibcException::SingleTypeVtable + 2, "St12length_error", &_ZTISt11logic_error_nid_postfix};
LibcException::ExceptionVtable _ZTVSt12length_error_nid_postfix {0, &_ZTISt12length_error_nid_postfix, LibcException::GuestDestroyMessage_nid_no_patch, LibcException::GuestDeleteMessage_nid_no_patch, LibcException::GuestMessageWhat_nid_no_patch};
void APS5_VABI _ZNSt12length_errorD1Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::DestroyMessage(self); }
void APS5_VABI _ZNSt12length_errorD2Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::DestroyMessage(self); }
void APS5_VABI _ZNSt12length_errorD0Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::DeleteMessage(self); }
const char* APS5_VABI _ZNKSt12length_error4whatEv_nid_postfix(const LibcException::ExceptionObject* self) { return LibcException::MessageWhat(self); }
void APS5_VABI _ZNSt12length_errorC1EPKc_nid_postfix(LibcException::ExceptionObject* self, const char* message) { LibcException::Construct(self, _ZTVSt12length_error_nid_postfix, message); }
void APS5_VABI _ZNSt12length_errorC2EPKc_nid_postfix(LibcException::ExceptionObject* self, const char* message) { LibcException::Construct(self, _ZTVSt12length_error_nid_postfix, message); }
void APS5_VABI _ZNSt12length_errorC1ERKS__nid_postfix(LibcException::ExceptionObject* self, const LibcException::ExceptionObject* source) { LibcException::Copy(self, source, _ZTVSt12length_error_nid_postfix); }
void APS5_VABI _ZNSt12length_errorC2ERKS__nid_postfix(LibcException::ExceptionObject* self, const LibcException::ExceptionObject* source) { LibcException::Copy(self, source, _ZTVSt12length_error_nid_postfix); }
LibcException::ExceptionObject* APS5_VABI _ZNSt12length_erroraSERKS__nid_postfix(LibcException::ExceptionObject* self, const LibcException::ExceptionObject* source) { return LibcException::Assign(self, source); }

LibcException::TypeRecord _ZTISt12system_error_nid_postfix {LibcException::SingleTypeVtable + 2, "St12system_error", &_ZTISt13runtime_error_nid_postfix};
LibcException::ExceptionVtable _ZTVSt12system_error_nid_postfix {0, &_ZTISt12system_error_nid_postfix, LibcException::GuestDestroyMessage_nid_no_patch, LibcException::GuestDeleteMessage_nid_no_patch, LibcException::GuestMessageWhat_nid_no_patch};
void APS5_VABI _ZNSt12system_errorD1Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::DestroyMessage(self); }
void APS5_VABI _ZNSt12system_errorD2Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::DestroyMessage(self); }
void APS5_VABI _ZNSt12system_errorD0Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::DeleteMessage(self); }
const char* APS5_VABI _ZNKSt12system_error4whatEv_nid_postfix(const LibcException::ExceptionObject* self) { return LibcException::MessageWhat(self); }
void APS5_VABI _ZNSt12system_errorC1ERKS__nid_postfix(LibcException::SystemErrorObject* self, const LibcException::SystemErrorObject* source) {
    LibcException::Copy(&self->base, &source->base, _ZTVSt12system_error_nid_postfix);
    self->code = source->code;
}
void APS5_VABI _ZNSt12system_errorC2ERKS__nid_postfix(LibcException::SystemErrorObject* self, const LibcException::SystemErrorObject* source) {
    LibcException::Copy(&self->base, &source->base, _ZTVSt12system_error_nid_postfix);
    self->code = source->code;
}
void APS5_VABI LibcExceptionConstructSystemError_nid_no_patch(LibcException::SystemErrorObject* self, LibcException::ErrorCode code, const char* message) {
    if (!code.category) throw std::invalid_argument(std::string(__func__) + ": null category");
    std::string what = message ? message : "";
    if (!what.empty()) what += ": ";
    what += LibcException::ErrorCodeMessage(code);
    LibcException::Construct(&self->base, _ZTVSt12system_error_nid_postfix, what.c_str());
    self->code = code;
}
void APS5_VABI _ZNSt12system_errorC2ESt10error_codePKc_nid_postfix(LibcException::SystemErrorObject* self, LibcException::ErrorCode code, const char* message) {
    LibcExceptionConstructSystemError_nid_no_patch(self, code, message);
}
LibcException::SystemErrorObject* APS5_VABI _ZNSt12system_erroraSERKS__nid_postfix(LibcException::SystemErrorObject* self, const LibcException::SystemErrorObject* source) {
    LibcException::Assign(&self->base, &source->base);
    self->code = source->code;
    return self;
}

LibcException::TypeRecord _ZTISt11regex_error_nid_postfix {LibcException::SingleTypeVtable + 2, "St11regex_error", &_ZTISt13runtime_error_nid_postfix};
LibcException::ExceptionVtable _ZTVSt11regex_error_nid_postfix {0, &_ZTISt11regex_error_nid_postfix, LibcException::GuestDestroyMessage_nid_no_patch, LibcException::GuestDeleteMessage_nid_no_patch, LibcException::GuestMessageWhat_nid_no_patch};
void APS5_VABI _ZNSt11regex_errorD1Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::DestroyMessage(self); }
void APS5_VABI _ZNSt11regex_errorD2Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::DestroyMessage(self); }
void APS5_VABI _ZNSt11regex_errorD0Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::DeleteMessage(self); }
const char* APS5_VABI _ZNKSt11regex_error4whatEv_nid_postfix(const LibcException::ExceptionObject* self) { return LibcException::MessageWhat(self); }
void APS5_VABI _ZNSt11regex_errorC1ERKS__nid_postfix(LibcException::ExceptionObject* self, const LibcException::ExceptionObject* source) { LibcException::Copy(self, source, _ZTVSt11regex_error_nid_postfix); }
void APS5_VABI _ZNSt11regex_errorC2ERKS__nid_postfix(LibcException::ExceptionObject* self, const LibcException::ExceptionObject* source) { LibcException::Copy(self, source, _ZTVSt11regex_error_nid_postfix); }
LibcException::ExceptionObject* APS5_VABI _ZNSt11regex_erroraSERKS__nid_postfix(LibcException::ExceptionObject* self, const LibcException::ExceptionObject* source) { return LibcException::Assign(self, source); }

static_assert(sizeof(LibcException::LibcxxRegexErrorObject) == 24);
static_assert(offsetof(LibcException::LibcxxRegexErrorObject, code) == 16);

LibcException::TypeRecord _ZTINSt3__111regex_errorE_nid_postfix {
    LibcException::SingleTypeVtable + 2, "NSt3__111regex_errorE", &_ZTISt13runtime_error_nid_postfix,
};
static const LibcException::ExceptionVtable LibcxxRegexErrorVtable {
    0, &_ZTINSt3__111regex_errorE_nid_postfix, LibcException::GuestDestroyMessage_nid_no_patch,
    LibcException::GuestDeleteMessage_nid_no_patch, LibcException::GuestMessageWhat_nid_no_patch,
};

void APS5_VABI _ZNSt3__111regex_errorC1ENS_15regex_constants10error_typeE_nid_postfix(LibcException::LibcxxRegexErrorObject* self, std::int32_t code) {
    LibcException::Construct(&self->base, LibcxxRegexErrorVtable, LibcException::LibcxxRegexErrorMessage(code));
    self->code = code;
}

void APS5_VABI _ZNSt3__111regex_errorD1Ev_nid_postfix(LibcException::LibcxxRegexErrorObject* self) noexcept {
    LibcException::DestroyMessage(&self->base);
}

LibcException::TypeRecord _ZTISt11range_error_nid_postfix {LibcException::SingleTypeVtable + 2, "St11range_error", &_ZTISt13runtime_error_nid_postfix};
LibcException::ExceptionVtable _ZTVSt11range_error_nid_postfix {0, &_ZTISt11range_error_nid_postfix, LibcException::GuestDestroyMessage_nid_no_patch, LibcException::GuestDeleteMessage_nid_no_patch, LibcException::GuestMessageWhat_nid_no_patch};
void APS5_VABI _ZNSt11range_errorD1Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::DestroyMessage(self); }
void APS5_VABI _ZNSt11range_errorD2Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::DestroyMessage(self); }
void APS5_VABI _ZNSt11range_errorD0Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::DeleteMessage(self); }

LibcException::TypeRecord _ZTISt14overflow_error_nid_postfix {LibcException::SingleTypeVtable + 2, "St14overflow_error", &_ZTISt13runtime_error_nid_postfix};
LibcException::ExceptionVtable _ZTVSt14overflow_error_nid_postfix {0, &_ZTISt14overflow_error_nid_postfix, LibcException::GuestDestroyMessage_nid_no_patch, LibcException::GuestDeleteMessage_nid_no_patch, LibcException::GuestMessageWhat_nid_no_patch};
void APS5_VABI _ZNSt14overflow_errorD1Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::DestroyMessage(self); }
void APS5_VABI _ZNSt14overflow_errorC1EPKc_nid_postfix(LibcException::ExceptionObject* self, const char* message) { LibcException::Construct(self, _ZTVSt14overflow_error_nid_postfix, message); }

LibcException::TypeRecord _ZTISt15underflow_error_nid_postfix {LibcException::SingleTypeVtable + 2, "St15underflow_error", &_ZTISt13runtime_error_nid_postfix};
LibcException::ExceptionVtable _ZTVSt15underflow_error_nid_postfix {0, &_ZTISt15underflow_error_nid_postfix, LibcException::GuestDestroyMessage_nid_no_patch, LibcException::GuestDeleteMessage_nid_no_patch, LibcException::GuestMessageWhat_nid_no_patch};
void APS5_VABI _ZNSt15underflow_errorD1Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::DestroyMessage(self); }

LibcException::TypeRecord _ZTINSt8ios_base7failureE_nid_postfix {LibcException::SingleTypeVtable + 2, "NSt8ios_base7failureE", &_ZTISt12system_error_nid_postfix};
LibcException::ExceptionVtable _ZTVNSt8ios_base7failureE_nid_postfix {0, &_ZTINSt8ios_base7failureE_nid_postfix, LibcException::GuestDestroyMessage_nid_no_patch, LibcException::GuestDeleteMessage_nid_no_patch, LibcException::GuestMessageWhat_nid_no_patch};
void APS5_VABI _ZNSt8ios_base7failureD1Ev_nid_no_patch(LibcException::ExceptionObject* self) { LibcException::DestroyMessage(self); }

void APS5_VABI _ZNSt8ios_base7failureD1Ev_nid_postfix(LibcException::ExceptionObject* self) {
    _ZNSt8ios_base7failureD1Ev_nid_no_patch(self);
}
void APS5_VABI _ZNSt8ios_base7failureD2Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::DestroyMessage(self); }
void APS5_VABI _ZNSt8ios_base7failureD0Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::DeleteMessage(self); }
const char* APS5_VABI _ZNKSt8ios_base7failure4whatEv_nid_postfix(const LibcException::ExceptionObject* self) { return LibcException::MessageWhat(self); }
void APS5_VABI _ZNSt8ios_base7failureC1EPKcRKSt10error_code_nid_postfix(LibcException::SystemErrorObject* self, const char* message, const LibcException::ErrorCode* code) {
    if (!code) GuestFault_nid_no_patch(__func__);
    LibcExceptionConstructSystemError_nid_no_patch(self, *code, message);
    self->base.vtable = &_ZTVNSt8ios_base7failureE_nid_postfix.destroy;
}
void APS5_VABI _ZNSt8ios_base7failureC2EPKcRKSt10error_code_nid_postfix(LibcException::SystemErrorObject* self, const char* message, const LibcException::ErrorCode* code) {
    _ZNSt8ios_base7failureC1EPKcRKSt10error_code_nid_postfix(self, message, code);
}
void APS5_VABI _ZNSt8ios_base7failureC1ERKS0__nid_postfix(LibcException::SystemErrorObject* self, const LibcException::SystemErrorObject* source) {
    LibcException::Copy(&self->base, &source->base, _ZTVNSt8ios_base7failureE_nid_postfix);
    self->code = source->code;
}

[[noreturn]] void APS5_VABI __cxa_bad_cast_nid_postfix() { LibcException::ThrowPlain(_ZTVSt8bad_cast_nid_postfix); }
[[noreturn]] void APS5_VABI __cxa_bad_typeid_nid_postfix() { LibcException::ThrowPlain(_ZTVSt10bad_typeid_nid_postfix); }
[[noreturn]] void APS5_VABI __cxa_throw_bad_array_new_length_nid_postfix() { LibcException::ThrowPlain(_ZTVSt20bad_array_new_length_nid_postfix); }
[[noreturn]] void APS5_VABI _ZSt6_ThrowRKSt20bad_array_new_length_nid_postfix(const LibcException::ExceptionObject*) { LibcException::ThrowPlain(_ZTVSt20bad_array_new_length_nid_postfix); }
[[noreturn]] void APS5_VABI _ZSt6_ThrowRKSt8bad_cast_nid_postfix(const LibcException::ExceptionObject*) { LibcException::ThrowPlain(_ZTVSt8bad_cast_nid_postfix); }
[[noreturn]] void APS5_VABI _ZSt11_Xbad_allocv_nid_no_patch() { LibcException::ThrowPlain(_ZTVSt9bad_alloc_nid_postfix); }

[[noreturn]] void APS5_VABI _ZSt11_Xbad_allocv_nid_postfix() {
    _ZSt11_Xbad_allocv_nid_no_patch();
}
[[noreturn]] void APS5_VABI _ZSt17__throw_bad_allocv_nid_postfix() {
    _ZSt11_Xbad_allocv_nid_no_patch();
}
[[noreturn]] void APS5_VABI _ZSt14_Xout_of_rangePKc_nid_no_patch(const char* message) { LibcException::ThrowMessage(_ZTVSt12out_of_range_nid_postfix, message); }

[[noreturn]] void APS5_VABI _ZSt14_Xout_of_rangePKc_nid_postfix(const char* message) {
    _ZSt14_Xout_of_rangePKc_nid_no_patch(message);
}
[[noreturn]] void APS5_VABI _ZSt14_Xlength_errorPKc_nid_no_patch(const char* message) { LibcException::ThrowMessage(_ZTVSt12length_error_nid_postfix, message); }

[[noreturn]] void APS5_VABI _ZSt14_Xlength_errorPKc_nid_postfix(const char* message) {
    _ZSt14_Xlength_errorPKc_nid_no_patch(message);
}
[[noreturn]] void APS5_VABI _ZSt18_Xinvalid_argumentPKc_nid_no_patch(const char* message) { LibcException::ThrowMessage(_ZTVSt16invalid_argument_nid_postfix, message); }

[[noreturn]] void APS5_VABI _ZSt18_Xinvalid_argumentPKc_nid_postfix(const char* message) {
    _ZSt18_Xinvalid_argumentPKc_nid_no_patch(message);
}
[[noreturn]] void APS5_VABI _ZSt15_Xruntime_errorPKc_nid_postfix(const char* message) { LibcException::ThrowMessage(_ZTVSt13runtime_error_nid_postfix, message); }
[[noreturn]] void APS5_VABI _ZSt13_Xrange_errorPKc_nid_postfix(const char* message) { LibcException::ThrowMessage(_ZTVSt11range_error_nid_postfix, message); }
[[noreturn]] void APS5_VABI LibcThrowOverflowError_nid_no_patch(const char* message) { LibcException::ThrowMessage(_ZTVSt14overflow_error_nid_postfix, message); }
[[noreturn]] void APS5_VABI LibcThrowBadException_nid_no_patch() { LibcException::ThrowPlain(BadExceptionTable); }
[[noreturn]] void APS5_VABI _ZSt19_Xbad_function_callv_nid_no_patch() { LibcException::ThrowPlain(_ZTVSt17bad_function_call_nid_postfix); }

[[noreturn]] void APS5_VABI _ZSt19_Xbad_function_callv_nid_postfix() {
    _ZSt19_Xbad_function_callv_nid_no_patch();
}
[[noreturn]] void APS5_VABI _ZSt19_Throw_bad_weak_ptrv_nid_postfix() { LibcException::ThrowPlain(_ZTVSt12bad_weak_ptr_nid_postfix); }
[[noreturn]] void APS5_VABI _ZSt26__throw_bad_variant_accessv_nid_postfix() { LibcException::ThrowPlain(_ZTVSt18bad_variant_access_nid_postfix); }
[[noreturn]] void APS5_VABI _ZSt26_Throw_bad_optional_accessv_nid_postfix() { LibcException::ThrowPlain(_ZTVSt19bad_optional_access_nid_postfix); }
static const LibcException::TypeRecord BadAnyCastType {LibcException::SingleTypeVtable + 2, "St12bad_any_cast", &_ZTISt8bad_cast_nid_postfix};
static const LibcException::ExceptionVtable BadAnyCastTable {0, &BadAnyCastType, LibcException::GuestDestroyMessage_nid_no_patch, LibcException::GuestDeleteMessage_nid_no_patch, LibcException::GuestMessageWhat_nid_no_patch};
static const LibcException::TypeRecord BadNodeAccessType {LibcException::SingleTypeVtable + 2, "St16_Bad_node_access", &_ZTISt11logic_error_nid_postfix};
static const LibcException::ExceptionVtable BadNodeAccessTable {0, &BadNodeAccessType, LibcException::GuestDestroyMessage_nid_no_patch, LibcException::GuestDeleteMessage_nid_no_patch, LibcException::GuestMessageWhat_nid_no_patch};
[[noreturn]] void APS5_VABI _ZSt19_Throw_bad_any_castPKc_nid_postfix(const char* message) {
    if (message == nullptr) GuestFault_nid_no_patch(__func__);
    LibcException::ThrowMessage(BadAnyCastTable, message);
}
[[noreturn]] void APS5_VABI _ZSt22_Throw_bad_node_accessPKc_nid_postfix(const char* message) {
    if (message == nullptr) GuestFault_nid_no_patch(__func__);
    LibcException::ThrowMessage(BadNodeAccessTable, message);
}
[[noreturn]] void APS5_VABI _ZSt13_Xregex_errorNSt15regex_constants10error_typeE_nid_no_patch(std::regex_constants::error_type code) {
    struct RegexObject { LibcException::ExceptionObject base; std::regex_constants::error_type code; };
    auto* object = static_cast<RegexObject*>(__cxa_allocate_exception_nid_postfix(sizeof(RegexObject)));
    LibcException::Construct(&object->base, _ZTVSt11regex_error_nid_postfix, "regular expression error");
    object->code = code;
    __cxa_throw_nid_postfix(object, reinterpret_cast<std::type_info*>(&_ZTISt11regex_error_nid_postfix),
        reinterpret_cast<decltype(LibcException::Header::destructor)>(LibcException::DestroyGuestMessage_nid_no_patch));
}

[[noreturn]] void APS5_VABI _ZSt13_Xregex_errorNSt15regex_constants10error_typeE_nid_postfix(std::regex_constants::error_type code) {
    _ZSt13_Xregex_errorNSt15regex_constants10error_typeE_nid_no_patch(code);
}
[[noreturn]] void ThrowCppError_nid_no_patch(int code) {
    LibcException::ThrowCppError(code, _ZTVSt12system_error_nid_postfix, false);
}
}

namespace LibcException::Libcxx {
struct String { unsigned char bytes[24]; };
static_assert(sizeof(LibcxxErrorCode) == 16 && offsetof(LibcxxErrorCode, category) == 8);
static_assert(sizeof(LibcxxSystemErrorObject) == 32 && offsetof(LibcxxSystemErrorObject, code) == 16);

static String* FillString(String* result, const std::string& text) {
    if (!result) throw std::invalid_argument("std::__1::error_category::message: null result");
    String value {};
    const std::uint64_t size = text.size();
    if (size < 23) {
        value.bytes[0] = static_cast<unsigned char>(size << 1);
        std::memcpy(value.bytes + 1, text.data(), size);
    } else {
        const std::uint64_t allocation = (size + 16) & ~std::uint64_t{15};
        char* storage = static_cast<char*>(_Znwm_nid_postfix(allocation));
        std::memcpy(storage, text.c_str(), size + 1);
        const std::uint64_t words[] {allocation | 1, size, reinterpret_cast<std::uintptr_t>(storage)};
        std::memcpy(value.bytes, words, sizeof(words));
    }
    std::memcpy(result, &value, sizeof(value));
    return result;
}
static std::string ReadString(const String* source) {
    if (!source) throw std::invalid_argument("std::__1::system_error: null what string");
    String value {};
    std::memcpy(&value, source, sizeof(value));
    if ((value.bytes[0] & 1) == 0) {
        const std::size_t size = value.bytes[0] >> 1;
        if (size > 22) throw std::invalid_argument("std::__1::system_error: invalid short what string");
        return std::string(reinterpret_cast<const char*>(value.bytes + 1), size);
    }
    std::uint64_t words[3] {};
    std::memcpy(words, value.bytes, sizeof(words));
    if (!words[2]) throw std::invalid_argument("std::__1::system_error: invalid long what string");
    return std::string(reinterpret_cast<const char*>(static_cast<std::uintptr_t>(words[2])), words[1]);
}
static void ReleaseString(const String& value) {
    if ((value.bytes[0] & 1) == 0) return;
    std::uint64_t data = 0;
    std::memcpy(&data, value.bytes + 16, sizeof(data));
    _ZdlPv_nid_postfix(reinterpret_cast<void*>(static_cast<std::uintptr_t>(data)));
}
static std::string StrerrorMessage(int value) {
    char buffer[1024] {};
    const int saved = *__error_nid_postfix();
    const int result = strerror_r_nid_postfix(value, buffer, sizeof(buffer));
    *__error_nid_postfix() = saved;
    if (result != 0 || !buffer[0]) return "Unknown error " + std::to_string(value);
    return buffer;
}
static bool BeyondLast(int value) { return value >= sys_nerr_nid_postfix; }

static const char* APS5_VABI GenericName_nid_no_patch(const CategoryObject*) { return "generic"; }
static const char* APS5_VABI SystemName_nid_no_patch(const CategoryObject*) { return "system"; }
static String* APS5_VABI GenericMessage_nid_no_patch(String* result, const CategoryObject*, int value) {
    return FillString(result, BeyondLast(value) ? "unspecified generic_category error" : StrerrorMessage(value));
}
static String* APS5_VABI SystemMessage_nid_no_patch(String* result, const CategoryObject*, int value) {
    return FillString(result, BeyondLast(value) ? "unspecified system_category error" : StrerrorMessage(value));
}
static LibcxxErrorCode APS5_VABI Condition_nid_no_patch(const CategoryObject* self, int value) { return {value, 0, self}; }
static bool APS5_VABI EquivalentCondition_nid_no_patch(const CategoryObject* self, int value, const LibcxxErrorCode* condition) {
    using Mapping = LibcxxErrorCode (APS5_VABI *)(const CategoryObject*, int);
    const auto mapped = reinterpret_cast<Mapping>(const_cast<void*>(static_cast<const void* const*>(self->vtable)[3]))(self, value);
    return condition->category == mapped.category && condition->value == mapped.value;
}
static bool APS5_VABI EquivalentCode_nid_no_patch(const CategoryObject* self, const LibcxxErrorCode* code, int value) {
    return code->category == self && code->value == value;
}

const TypeRecord DoMessageType {SingleTypeVtable + 2, "NSt3__112__do_messageE", &_ZTINSt3__114error_categoryE_nid_postfix};
const TypeRecord GenericCategoryType {SingleTypeVtable + 2, "NSt3__124__generic_error_categoryE", &DoMessageType};
const TypeRecord SystemCategoryType {SingleTypeVtable + 2, "NSt3__123__system_error_categoryE", &DoMessageType};
const void* const GenericCategoryVtable[] {
    nullptr, &GenericCategoryType,
    reinterpret_cast<const void*>(CategoryDestroy_nid_no_patch), reinterpret_cast<const void*>(CategoryDelete_nid_no_patch),
    reinterpret_cast<const void*>(GenericName_nid_no_patch), reinterpret_cast<const void*>(Condition_nid_no_patch),
    reinterpret_cast<const void*>(EquivalentCondition_nid_no_patch), reinterpret_cast<const void*>(EquivalentCode_nid_no_patch),
    reinterpret_cast<const void*>(GenericMessage_nid_no_patch)
};
const CategoryObject GenericCategory {GenericCategoryVtable + 2};
static LibcxxErrorCode APS5_VABI SystemCondition_nid_no_patch(const CategoryObject* self, int value) {
    return {value, 0, BeyondLast(value) ? self : &GenericCategory};
}
const void* const SystemCategoryVtable[] {
    nullptr, &SystemCategoryType,
    reinterpret_cast<const void*>(CategoryDestroy_nid_no_patch), reinterpret_cast<const void*>(CategoryDelete_nid_no_patch),
    reinterpret_cast<const void*>(SystemName_nid_no_patch), reinterpret_cast<const void*>(SystemCondition_nid_no_patch),
    reinterpret_cast<const void*>(EquivalentCondition_nid_no_patch), reinterpret_cast<const void*>(EquivalentCode_nid_no_patch),
    reinterpret_cast<const void*>(SystemMessage_nid_no_patch)
};
const CategoryObject SystemCategory {SystemCategoryVtable + 2};

static void WriteCodeMessage(String* result, const LibcxxErrorCode& code) {
    using Message = String* (APS5_VABI *)(String*, const CategoryObject*, int);
    const auto message = reinterpret_cast<Message>(const_cast<void*>(static_cast<const void* const*>(code.category->vtable)[6]));
    message(result, code.category, code.value);
}
static std::string CodeMessage(const LibcxxErrorCode& code) {
    String text {};
    WriteCodeMessage(&text, code);
    std::string result;
    try { result = ReadString(&text); }
    catch (...) { ReleaseString(text); throw; }
    ReleaseString(text);
    return result;
}
static void ConstructSystemError(LibcxxSystemErrorObject* self, LibcxxErrorCode code, std::string what) {
    if (!code.category) throw std::invalid_argument("std::__1::system_error: null error category");
    if (code.value != 0) {
        if (!what.empty()) what += ": ";
        what += CodeMessage(code);
    }
    Construct(&self->base, _ZTVNSt3__112system_errorE_nid_postfix, what.c_str());
    self->code = code;
}
static std::string WhatArgument(const char* what) {
    if (!what) throw std::invalid_argument("std::__1::system_error: null what argument");
    return what;
}

static_assert(sizeof(LibcxxFutureErrorObject) == 32 && offsetof(LibcxxFutureErrorObject, code) == 16);
static const char* APS5_VABI FutureName_nid_no_patch(const CategoryObject*) { return "future"; }
static String* APS5_VABI FutureMessage_nid_no_patch(String* result, const CategoryObject*, int value) {
    static constexpr const char* broken = "The associated promise has been destructed prior to the associated state becoming ready.";
    static constexpr const char* messages[] {
        broken, "The future has already been retrieved from the promise or packaged_task.",
        "The state of the promise has already been set.", "Operation not permitted on an object without an associated state.", broken
    };
    return FillString(result, value >= 0 && value <= 4 ? messages[value] : "unspecified future_errc value\n");
}
const TypeRecord FutureErrorCategoryType {SingleTypeVtable + 2, "NSt3__123__future_error_categoryE", &DoMessageType};
const void* const FutureErrorCategoryVtable[] {
    nullptr, &FutureErrorCategoryType,
    reinterpret_cast<const void*>(CategoryDestroy_nid_no_patch), reinterpret_cast<const void*>(CategoryDelete_nid_no_patch),
    reinterpret_cast<const void*>(FutureName_nid_no_patch), reinterpret_cast<const void*>(Condition_nid_no_patch),
    reinterpret_cast<const void*>(EquivalentCondition_nid_no_patch), reinterpret_cast<const void*>(EquivalentCode_nid_no_patch),
    reinterpret_cast<const void*>(FutureMessage_nid_no_patch)
};
const CategoryObject FutureErrorCategory {FutureErrorCategoryVtable + 2};
const TypeRecord SharedCountType {ClassTypeVtable + 2, "NSt3__114__shared_countE", nullptr};
}

extern "C" {
extern constinit const LibcException::TypeRecord _ZTINSt3__114error_categoryE_nid_postfix {
    LibcException::ClassTypeVtable + 2, "NSt3__114error_categoryE", nullptr,
};
void APS5_VABI _ZNSt3__114error_categoryD2Ev_nid_postfix(LibcException::CategoryObject*) noexcept {}
const LibcException::CategoryObject* APS5_VABI _ZNSt3__116generic_categoryEv_nid_postfix() noexcept {
    return &LibcException::Libcxx::GenericCategory;
}
const LibcException::CategoryObject* APS5_VABI _ZNSt3__115system_categoryEv_nid_postfix() noexcept {
    return &LibcException::Libcxx::SystemCategory;
}
void* APS5_VABI _ZNKSt3__110error_code7messageEv_nid_postfix(void* result, const LibcException::LibcxxErrorCode* self) {
    if (!self || !self->category) throw std::invalid_argument("std::__1::error_code::message: null error category");
    LibcException::Libcxx::WriteCodeMessage(static_cast<LibcException::Libcxx::String*>(result), *self);
    return result;
}
void* APS5_VABI _ZNKSt3__115error_condition7messageEv_nid_postfix(void* result, const LibcException::LibcxxErrorCode* self) {
    if (!self || !self->category) throw std::invalid_argument("std::__1::error_condition::message: null error category");
    LibcException::Libcxx::WriteCodeMessage(static_cast<LibcException::Libcxx::String*>(result), *self);
    return result;
}

extern constinit const LibcException::TypeRecord _ZTINSt3__112system_errorE_nid_postfix {
    LibcException::SingleTypeVtable + 2, "NSt3__112system_errorE", &_ZTISt13runtime_error_nid_postfix,
};
void APS5_VABI _ZNSt3__112system_errorD1Ev_nid_postfix(LibcException::LibcxxSystemErrorObject* self) noexcept {
    LibcException::DestroyMessage(&self->base);
}
void APS5_VABI _ZNSt3__112system_errorD2Ev_nid_postfix(LibcException::LibcxxSystemErrorObject* self) noexcept {
    LibcException::DestroyMessage(&self->base);
}
extern constinit const LibcException::ExceptionVtable _ZTVNSt3__112system_errorE_nid_postfix {
    0, &_ZTINSt3__112system_errorE_nid_postfix, LibcException::GuestDestroyMessage_nid_no_patch,
    LibcException::GuestDeleteMessage_nid_no_patch, LibcException::GuestMessageWhat_nid_no_patch,
};
void APS5_VABI _ZNSt3__112system_errorC1ENS_10error_codeEPKc_nid_postfix(
    LibcException::LibcxxSystemErrorObject* self, LibcException::LibcxxErrorCode code, const char* what) {
    LibcException::Libcxx::ConstructSystemError(self, code, LibcException::Libcxx::WhatArgument(what));
}
void APS5_VABI _ZNSt3__112system_errorC2ENS_10error_codeEPKc_nid_postfix(
    LibcException::LibcxxSystemErrorObject* self, LibcException::LibcxxErrorCode code, const char* what) {
    LibcException::Libcxx::ConstructSystemError(self, code, LibcException::Libcxx::WhatArgument(what));
}
void APS5_VABI _ZNSt3__112system_errorC1ENS_10error_codeERKNS_12basic_stringIcNS_11char_traitsIcEENS_9allocatorIcEEEE_nid_postfix(
    LibcException::LibcxxSystemErrorObject* self, LibcException::LibcxxErrorCode code, const void* what) {
    LibcException::Libcxx::ConstructSystemError(self, code,
        LibcException::Libcxx::ReadString(static_cast<const LibcException::Libcxx::String*>(what)));
}
void APS5_VABI _ZNSt3__112system_errorC2ENS_10error_codeERKNS_12basic_stringIcNS_11char_traitsIcEENS_9allocatorIcEEEE_nid_postfix(
    LibcException::LibcxxSystemErrorObject* self, LibcException::LibcxxErrorCode code, const void* what) {
    _ZNSt3__112system_errorC1ENS_10error_codeERKNS_12basic_stringIcNS_11char_traitsIcEENS_9allocatorIcEEEE_nid_postfix(self, code, what);
}
void APS5_VABI _ZNSt3__112system_errorC1ENS_10error_codeE_nid_postfix(LibcException::LibcxxSystemErrorObject* self, LibcException::LibcxxErrorCode code) {
    LibcException::Libcxx::ConstructSystemError(self, code, {});
}
[[noreturn]] void APS5_VABI _ZNSt3__120__throw_system_errorEiPKc_nid_postfix(int value, const char* what) {
    auto text = LibcException::Libcxx::WhatArgument(what);
    const LibcException::LibcxxErrorCode code {value, 0, &LibcException::Libcxx::SystemCategory};
    auto* object = static_cast<LibcException::LibcxxSystemErrorObject*>(
        __cxa_allocate_exception_nid_postfix(sizeof(LibcException::LibcxxSystemErrorObject)));
    try {
        LibcException::Libcxx::ConstructSystemError(object, code, std::move(text));
    } catch (...) {
        __cxa_free_exception_nid_postfix(object);
        throw;
    }
    __cxa_throw_nid_postfix(object, reinterpret_cast<std::type_info*>(const_cast<LibcException::TypeRecord*>(&_ZTINSt3__112system_errorE_nid_postfix)),
        reinterpret_cast<decltype(LibcException::Header::destructor)>(LibcException::DestroyGuestMessage_nid_no_patch));
}

const LibcException::CategoryObject* APS5_VABI _ZNSt3__115future_categoryEv_nid_postfix() noexcept {
    return &LibcException::Libcxx::FutureErrorCategory;
}
constinit const LibcException::TypeRecord _ZTINSt3__112future_errorE_nid_postfix {
    LibcException::SingleTypeVtable + 2, "NSt3__112future_errorE", &_ZTISt11logic_error_nid_postfix,
};
extern constinit const LibcException::ExceptionVtable _ZTVNSt3__112future_errorE_nid_postfix {
    0, &_ZTINSt3__112future_errorE_nid_postfix, LibcException::GuestDestroyMessage_nid_no_patch, LibcException::GuestDeleteMessage_nid_no_patch, LibcException::GuestMessageWhat_nid_no_patch,
};
void APS5_VABI _ZNSt3__112future_errorC1ENS_10error_codeE_nid_postfix(LibcException::LibcxxFutureErrorObject* self, LibcException::LibcxxErrorCode code) {
    if (!code.category) throw std::invalid_argument("std::__1::future_error: null error category");
    LibcException::Construct(&self->base, _ZTVNSt3__112future_errorE_nid_postfix, LibcException::Libcxx::CodeMessage(code).c_str());
    self->code = code;
}
void APS5_VABI _ZNSt3__112future_errorD1Ev_nid_postfix(LibcException::LibcxxFutureErrorObject* self) noexcept {
    LibcException::DestroyMessage(&self->base);
}
constinit const LibcException::TypeRecord _ZTINSt3__117__assoc_sub_stateE_nid_postfix {
    LibcException::SingleTypeVtable + 2, "NSt3__117__assoc_sub_stateE", &LibcException::Libcxx::SharedCountType,
};
}

namespace LibcException::Libcxx {
static const char* APS5_VABI IostreamName_nid_no_patch(const CategoryObject*) { return "iostream"; }
static String* APS5_VABI IostreamMessage_nid_no_patch(String* result, const CategoryObject*, int value) {
    return FillString(result, value == 1 || BeyondLast(value) ? "unspecified iostream_category error" : StrerrorMessage(value));
}
const TypeRecord IostreamCategoryType {SingleTypeVtable + 2, "NSt3__119__iostream_categoryE", &DoMessageType};
const void* const IostreamCategoryVtable[] {
    nullptr, &IostreamCategoryType,
    reinterpret_cast<const void*>(CategoryDestroy_nid_no_patch), reinterpret_cast<const void*>(CategoryDelete_nid_no_patch),
    reinterpret_cast<const void*>(IostreamName_nid_no_patch), reinterpret_cast<const void*>(Condition_nid_no_patch),
    reinterpret_cast<const void*>(EquivalentCondition_nid_no_patch), reinterpret_cast<const void*>(EquivalentCode_nid_no_patch),
    reinterpret_cast<const void*>(IostreamMessage_nid_no_patch)
};
const CategoryObject IostreamCategory {IostreamCategoryVtable + 2};

static void ConstructFailure(LibcxxSystemErrorObject* self, std::string what, const LibcxxErrorCode* code) {
    if (!code) throw std::invalid_argument("std::__1::ios_base::failure: null error code");
    ConstructSystemError(self, *code, std::move(what));
    self->base.vtable = &_ZTVNSt3__18ios_base7failureE_nid_postfix.destroy;
}
static void APS5_VABI DeleteFailure_nid_no_patch(ExceptionObject* self) noexcept {
    DestroyMessage(self);
    _ZdlPv_nid_postfix(self);
}
}

extern "C" {
const LibcException::CategoryObject* APS5_VABI _ZNSt3__117iostream_categoryEv_nid_postfix() noexcept {
    return &LibcException::Libcxx::IostreamCategory;
}
extern constinit const LibcException::TypeRecord _ZTINSt3__18ios_base7failureE_nid_postfix {
    LibcException::SingleTypeVtable + 2, "NSt3__18ios_base7failureE", &_ZTINSt3__112system_errorE_nid_postfix,
};
extern constinit const LibcException::ExceptionVtable _ZTVNSt3__18ios_base7failureE_nid_postfix {
    0, &_ZTINSt3__18ios_base7failureE_nid_postfix, LibcException::GuestDestroyMessage_nid_no_patch,
    LibcException::Libcxx::DeleteFailure_nid_no_patch, LibcException::GuestMessageWhat_nid_no_patch,
};
void APS5_VABI _ZNSt3__18ios_base7failureC1EPKcRKNS_10error_codeE_nid_postfix(
    LibcException::LibcxxSystemErrorObject* self, const char* what, const LibcException::LibcxxErrorCode* code) {
    LibcException::Libcxx::ConstructFailure(self, LibcException::Libcxx::WhatArgument(what), code);
}
void APS5_VABI _ZNSt3__18ios_base7failureC1ERKNS_12basic_stringIcNS_11char_traitsIcEENS_9allocatorIcEEEERKNS_10error_codeE_nid_postfix(
    LibcException::LibcxxSystemErrorObject* self, const void* what, const LibcException::LibcxxErrorCode* code) {
    LibcException::Libcxx::ConstructFailure(self,
        LibcException::Libcxx::ReadString(static_cast<const LibcException::Libcxx::String*>(what)), code);
}
void APS5_VABI _ZNSt3__18ios_base7failureD1Ev_nid_postfix(LibcException::LibcxxSystemErrorObject* self) noexcept {
    LibcException::DestroyMessage(&self->base);
}
void APS5_VABI _ZNSt3__18ios_base7failureD2Ev_nid_postfix(LibcException::LibcxxSystemErrorObject* self) noexcept {
    LibcException::DestroyMessage(&self->base);
}
}

namespace LibcException::SceV2 {
static const char* APS5_VABI BadOptionalAccessWhat_nid_no_patch(const ExceptionObject*) { return "Bad optional access"; }
static const char* APS5_VABI BadWeakPtrWhat_nid_no_patch(const ExceptionObject*) { return "bad_weak_ptr"; }
static const char* APS5_VABI BadVariantAccessWhat_nid_no_patch(const ExceptionObject*) { return "bad variant access"; }
static const char* APS5_VABI BadFunctionCallWhat_nid_no_patch(const ExceptionObject*) { return "bad function call"; }
static const char* APS5_VABI BadAnyCastWhat_nid_no_patch(const ExceptionObject*) { return "Bad any_cast"; }
static const char* APS5_VABI FutureErrorWhat_nid_no_patch(const ExceptionObject* self) {
    return FutureErrorMessage(reinterpret_cast<const SystemErrorObject*>(self)->code.reserved);
}
}

extern "C" {
LibcException::TypeRecord _ZTINSt13__sce_cxxvers16_Error_exceptionE_nid_postfix {LibcException::SingleTypeVtable + 2, "NSt13__sce_cxxvers16_Error_exceptionE", &_ZTISt9exception_nid_postfix};
}

namespace LibcException::SceV2 {
constexpr ExceptionVtable MessageTable(const TypeRecord& type) {
    return {0, &type, GuestDestroyMessage_nid_no_patch, GuestDeleteMessage_nid_no_patch, GuestMessageWhat_nid_no_patch};
}
constexpr ExceptionVtable PlainTable(const TypeRecord& type, const char* (APS5_VABI *what)(const ExceptionObject*)) {
    return {0, &type, GuestDestroyPlain_nid_no_patch, GuestDeletePlain_nid_no_patch, what};
}
const ExceptionVtable ErrorException = MessageTable(_ZTINSt13__sce_cxxvers16_Error_exceptionE_nid_postfix);
const TypeRecord LogicErrorType {SingleTypeVtable + 2, "NSt8__sce_v211logic_errorE", &_ZTINSt13__sce_cxxvers16_Error_exceptionE_nid_postfix};
const TypeRecord LengthErrorType {SingleTypeVtable + 2, "NSt8__sce_v212length_errorE", &LogicErrorType};
const TypeRecord OutOfRangeType {SingleTypeVtable + 2, "NSt8__sce_v212out_of_rangeE", &LogicErrorType};
const TypeRecord InvalidArgumentType {SingleTypeVtable + 2, "NSt8__sce_v216invalid_argumentE", &LogicErrorType};
const TypeRecord RuntimeErrorType {SingleTypeVtable + 2, "NSt8__sce_v213runtime_errorE", &_ZTINSt13__sce_cxxvers16_Error_exceptionE_nid_postfix};
const TypeRecord OverflowErrorType {SingleTypeVtable + 2, "NSt8__sce_v214overflow_errorE", &RuntimeErrorType};
const TypeRecord RangeErrorType {SingleTypeVtable + 2, "NSt8__sce_v211range_errorE", &RuntimeErrorType};
const TypeRecord SystemErrorBaseType {SingleTypeVtable + 2, "NSt8__sce_v213_System_errorE", &RuntimeErrorType};
const TypeRecord SystemErrorType {SingleTypeVtable + 2, "NSt8__sce_v212system_errorE", &SystemErrorBaseType};
const TypeRecord IosFailureType {SingleTypeVtable + 2, "NSt8__sce_v28ios_base7failureE", &SystemErrorType};
const TypeRecord BadOptionalAccessType {SingleTypeVtable + 2, "NSt8__sce_v219bad_optional_accessE", &_ZTISt9exception_nid_postfix};
const TypeRecord BadWeakPtrType {SingleTypeVtable + 2, "NSt8__sce_v212bad_weak_ptrE", &_ZTISt9exception_nid_postfix};
const TypeRecord BadVariantAccessType {SingleTypeVtable + 2, "NSt8__sce_v218bad_variant_accessE", &_ZTISt9exception_nid_postfix};
const TypeRecord BadFunctionCallType {SingleTypeVtable + 2, "NSt8__sce_v217bad_function_callE", &_ZTISt9exception_nid_postfix};
const TypeRecord BadAnyCastType {SingleTypeVtable + 2, "NSt8__sce_v212bad_any_castE", &_ZTISt8bad_cast_nid_postfix};
const TypeRecord FormatErrorType {SingleTypeVtable + 2, "NSt8__sce_v212format_errorE", &RuntimeErrorType};
const TypeRecord FutureErrorType {SingleTypeVtable + 2, "NSt8__sce_v212future_errorE", &LogicErrorType};
const ExceptionVtable LengthError = MessageTable(LengthErrorType);
const ExceptionVtable OutOfRange = MessageTable(OutOfRangeType);
const ExceptionVtable InvalidArgument = MessageTable(InvalidArgumentType);
const ExceptionVtable RuntimeError = MessageTable(RuntimeErrorType);
const ExceptionVtable OverflowError = MessageTable(OverflowErrorType);
const ExceptionVtable RangeError = MessageTable(RangeErrorType);
const ExceptionVtable SystemError = MessageTable(SystemErrorType);
const ExceptionVtable IosFailure = MessageTable(IosFailureType);
const ExceptionVtable BadOptionalAccess = PlainTable(BadOptionalAccessType, BadOptionalAccessWhat_nid_no_patch);
const ExceptionVtable BadWeakPtr = PlainTable(BadWeakPtrType, BadWeakPtrWhat_nid_no_patch);
const ExceptionVtable BadVariantAccess = PlainTable(BadVariantAccessType, BadVariantAccessWhat_nid_no_patch);
const ExceptionVtable BadFunctionCall = PlainTable(BadFunctionCallType, BadFunctionCallWhat_nid_no_patch);
const ExceptionVtable BadAnyCast = PlainTable(BadAnyCastType, BadAnyCastWhat_nid_no_patch);
const ExceptionVtable FormatError = MessageTable(FormatErrorType);
const ExceptionVtable FutureError {0, &FutureErrorType, GuestDestroyMessage_nid_no_patch, GuestDeleteMessage_nid_no_patch, FutureErrorWhat_nid_no_patch};

[[noreturn]] void ThrowCopy(const ExceptionObject* source, const ExceptionVtable& table) {
    auto* object = static_cast<ExceptionObject*>(__cxa_allocate_exception_nid_postfix(sizeof(ExceptionObject)));
    Copy(object, source, table);
    __cxa_throw_nid_postfix(object, reinterpret_cast<std::type_info*>(const_cast<TypeRecord*>(table.type)),
        reinterpret_cast<decltype(Header::destructor)>(DestroyGuestMessage_nid_no_patch));
}
[[noreturn]] void ThrowSystemCopy(const SystemErrorObject* source, const ExceptionVtable& table) {
    auto* object = static_cast<SystemErrorObject*>(__cxa_allocate_exception_nid_postfix(sizeof(SystemErrorObject)));
    Copy(&object->base, &source->base, table);
    object->code = source->code;
    __cxa_throw_nid_postfix(object, reinterpret_cast<std::type_info*>(const_cast<TypeRecord*>(table.type)),
        reinterpret_cast<decltype(Header::destructor)>(DestroyGuestMessage_nid_no_patch));
}
}

extern "C" {
void APS5_VABI _ZNSt13__sce_cxxvers16_Error_exceptionC1EPKc_nid_postfix(LibcException::ExceptionObject* self, const char* message) { LibcException::Construct(self, LibcException::SceV2::ErrorException, message); }
void APS5_VABI _ZNSt13__sce_cxxvers16_Error_exceptionC2EPKc_nid_postfix(LibcException::ExceptionObject* self, const char* message) { LibcException::Construct(self, LibcException::SceV2::ErrorException, message); }
void APS5_VABI _ZNSt13__sce_cxxvers16_Error_exceptionC1ERKS0__nid_postfix(LibcException::ExceptionObject* self, const LibcException::ExceptionObject* source) { LibcException::Copy(self, source, LibcException::SceV2::ErrorException); }
void APS5_VABI _ZNSt13__sce_cxxvers16_Error_exceptionC2ERKS0__nid_postfix(LibcException::ExceptionObject* self, const LibcException::ExceptionObject* source) { LibcException::Copy(self, source, LibcException::SceV2::ErrorException); }
void APS5_VABI _ZNSt13__sce_cxxvers16_Error_exceptionD1Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::DestroyMessage(self); }
void APS5_VABI _ZNSt13__sce_cxxvers16_Error_exceptionD2Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::DestroyMessage(self); }
void APS5_VABI _ZNSt13__sce_cxxvers16_Error_exceptionD0Ev_nid_postfix(LibcException::ExceptionObject* self) { LibcException::DeleteMessage(self); }
const char* APS5_VABI _ZNKSt13__sce_cxxvers16_Error_exception4whatEv_nid_postfix(const LibcException::ExceptionObject* self) { return LibcException::MessageWhat(self); }

[[noreturn]] void APS5_VABI _ZNSt8__sce_v214_Xlength_errorEPKc_nid_postfix(const char* message) { LibcException::ThrowMessage(LibcException::SceV2::LengthError, message); }
[[noreturn]] void APS5_VABI _ZNSt8__sce_v214_Xout_of_rangeEPKc_nid_postfix(const char* message) { LibcException::ThrowMessage(LibcException::SceV2::OutOfRange, message); }
[[noreturn]] void APS5_VABI _ZNSt8__sce_v218_Xinvalid_argumentEPKc_nid_postfix(const char* message) { LibcException::ThrowMessage(LibcException::SceV2::InvalidArgument, message); }
[[noreturn]] void APS5_VABI _ZNSt8__sce_v215_Xruntime_errorEPKc_nid_postfix(const char* message) { LibcException::ThrowMessage(LibcException::SceV2::RuntimeError, message); }
[[noreturn]] void APS5_VABI _ZNSt8__sce_v216_Xoverflow_errorEPKc_nid_postfix(const char* message) { LibcException::ThrowMessage(LibcException::SceV2::OverflowError, message); }
[[noreturn]] void APS5_VABI _ZNSt8__sce_v211_Xbad_allocEv_nid_postfix() { LibcException::ThrowPlain(_ZTVSt9bad_alloc_nid_postfix); }
[[noreturn]] void APS5_VABI _ZNSt8__sce_v219_Xbad_function_callEv_nid_postfix() { LibcException::ThrowPlain(LibcException::SceV2::BadFunctionCall); }
[[noreturn]] void APS5_VABI _ZNSt8__sce_v26_ThrowERKNS_19bad_optional_accessE_nid_postfix(const LibcException::ExceptionObject*) { LibcException::ThrowPlain(LibcException::SceV2::BadOptionalAccess); }
[[noreturn]] void APS5_VABI _ZNSt8__sce_v26_ThrowERKNS_12bad_weak_ptrE_nid_postfix(const LibcException::ExceptionObject*) { LibcException::ThrowPlain(LibcException::SceV2::BadWeakPtr); }
[[noreturn]] void APS5_VABI _ZNSt8__sce_v26_ThrowERKNS_18bad_variant_accessE_nid_postfix(const LibcException::ExceptionObject*) { LibcException::ThrowPlain(LibcException::SceV2::BadVariantAccess); }
[[noreturn]] void APS5_VABI _ZNSt8__sce_v26_ThrowERKNS_11range_errorE_nid_postfix(const LibcException::ExceptionObject* error) { LibcException::SceV2::ThrowCopy(error, LibcException::SceV2::RangeError); }
[[noreturn]] void APS5_VABI _ZNSt8__sce_v26_ThrowERKNS_12system_errorE_nid_postfix(const LibcException::SystemErrorObject* error) { LibcException::SceV2::ThrowSystemCopy(error, LibcException::SceV2::SystemError); }
[[noreturn]] void APS5_VABI _ZNSt8__sce_v26_ThrowERKNS_12bad_any_castE_nid_postfix(const LibcException::ExceptionObject*) { LibcException::ThrowPlain(LibcException::SceV2::BadAnyCast); }
[[noreturn]] void APS5_VABI _ZNSt8__sce_v26_ThrowERKNS_12format_errorE_nid_postfix(const LibcException::ExceptionObject* error) { LibcException::SceV2::ThrowCopy(error, LibcException::SceV2::FormatError); }
[[noreturn]] void APS5_VABI _ZNSt8__sce_v26_ThrowERKNS_12future_errorE_nid_postfix(const LibcException::SystemErrorObject* error) { LibcException::SceV2::ThrowSystemCopy(error, LibcException::SceV2::FutureError); }
[[noreturn]] void APS5_VABI _ZNSt8__sce_v28ios_base6_ThrowERKNS0_7failureE_nid_postfix(const LibcException::SystemErrorObject* failure) { LibcException::SceV2::ThrowSystemCopy(failure, LibcException::SceV2::IosFailure); }
[[noreturn]] void APS5_VABI _ZNKSt8ios_base7failure8_DoraiseEv_nid_postfix(const LibcException::SystemErrorObject* self) {
    if (!self) throw std::invalid_argument("exception object is null");
    LibcException::SceV2::ThrowSystemCopy(self, _ZTVNSt8ios_base7failureE_nid_postfix);
}
[[noreturn]] void APS5_VABI _ZNKSt12system_error8_DoraiseEv_nid_postfix(const LibcException::SystemErrorObject* self) {
    if (!self) throw std::invalid_argument("exception object is null");
    auto* object = static_cast<LibcException::SystemErrorObject*>(__cxa_allocate_exception_nid_postfix(sizeof(LibcException::SystemErrorObject)));
    LibcException::Copy(&object->base, &self->base, _ZTVSt12system_error_nid_postfix);
    object->code = self->code;
    __cxa_throw_nid_postfix(object, reinterpret_cast<std::type_info*>(const_cast<LibcException::TypeRecord*>(_ZTVSt12system_error_nid_postfix.type)),
        reinterpret_cast<decltype(LibcException::Header::destructor)>(LibcException::DestroyGuestMessage_nid_no_patch));
}
[[noreturn]] void APS5_VABI _ZNSt8__sce_v216_Throw_Cpp_errorEi_nid_postfix(int code) { LibcException::ThrowCppError(code, LibcException::SceV2::SystemError, true); }

std::int64_t APS5_VABI _ZNSt8__sce_v216_Xtime_get_ticksEv_nid_postfix() { return _Xtime_get_ticks_nid_postfix(); }
const char* APS5_VABI _ZNSt8__sce_v213_Syserror_mapEi_nid_postfix(int value) {
    const char* message = LibcException::SceV2SyserrorMessage(value);
    return message ? message : "unknown error";
}
const char* APS5_VABI _ZNSt8__sce_v220_Syserror_map_searchEi_nid_postfix(int value) {
    return LibcException::SceV2SyserrorMessage(value);
}
LibcException::ClassTypeRecord _ZTISt14error_category_nid_postfix {LibcException::ClassTypeVtable + 2, "St14error_category"};
LibcException::TypeRecord _ZTISt22_Future_error_category_nid_postfix {LibcException::SingleTypeVtable + 2, "St22_Future_error_category", &LibcException::GenericCategoryType};
static void APS5_VABI FutureCategoryDelete_nid_no_patch(LibcException::CategoryObject*) {
    throw std::invalid_argument("std::error_category: the future category object is not heap allocated");
}
extern const void* const _ZTVSt22_Future_error_category_nid_postfix[] {
    nullptr, &_ZTISt22_Future_error_category_nid_postfix,
    reinterpret_cast<const void*>(LibcException::CategoryDestroy_nid_no_patch), reinterpret_cast<const void*>(FutureCategoryDelete_nid_no_patch),
    reinterpret_cast<const void*>(LibcException::FutureCategoryName_nid_no_patch), reinterpret_cast<const void*>(LibcException::FutureCategoryMessage_nid_no_patch),
    reinterpret_cast<const void*>(LibcException::CategoryCondition_nid_no_patch),
    reinterpret_cast<const void*>(LibcException::CategoryEquivalentCondition_nid_no_patch),
    reinterpret_cast<const void*>(LibcException::CategoryEquivalentCode_nid_no_patch)
};
static const LibcException::CategoryObject FutureCategory {_ZTVSt22_Future_error_category_nid_postfix + 2};
const LibcException::CategoryObject* APS5_VABI _ZSt15future_categoryv_nid_postfix() {
    return &FutureCategory;
}
LibcException::ErrorCode APS5_VABI _ZNKSt14error_category23default_error_conditionEi_nid_postfix(const LibcException::CategoryObject* self, int value) {
    return LibcException::CategoryCondition_nid_no_patch(self, value);
}
bool APS5_VABI _ZNKSt14error_category10equivalentEiRKSt15error_condition_nid_postfix(const LibcException::CategoryObject* self, int value, const LibcException::ErrorCode* condition) {
    return LibcException::CategoryEquivalentCondition_nid_no_patch(self, value, condition);
}
bool APS5_VABI _ZNKSt14error_category10equivalentERKSt10error_codei_nid_postfix(const LibcException::CategoryObject* self, const LibcException::ErrorCode* code, int value) {
    return LibcException::CategoryEquivalentCode_nid_no_patch(self, code, value);
}
void APS5_VABI _ZNSt14error_categoryD2Ev_nid_postfix(LibcException::CategoryObject*) {}
void APS5_VABI _ZNSt14error_categoryD1Ev_nid_postfix(LibcException::CategoryObject*) {}
[[noreturn]] void APS5_VABI _ZNSt14error_categoryD0Ev_nid_postfix(LibcException::CategoryObject*) {
    GuestFault_nid_no_patch(__func__);
}
LibcException::TypeRecord _ZTISt12future_error_nid_postfix {LibcException::SingleTypeVtable + 2, "St12future_error", &_ZTISt11logic_error_nid_postfix};
static void DestroyFutureErrorString(GuestLocale::String* message) {
    if (message->capacity > 15) _ZdlPv_nid_postfix(message->pointer);
    message->reserved = 0;
    message->size = 0;
    message->capacity = 15;
    std::memset(message->buffer, 0, sizeof(message->buffer));
}
static void APS5_VABI DestroyFutureError_nid_no_patch(LibcException::FutureErrorObject* self) {
    DestroyFutureErrorString(&self->message);
}
static void APS5_VABI DeleteFutureError_nid_no_patch(LibcException::FutureErrorObject* self) {
    DestroyFutureErrorString(&self->message);
    _ZdlPv_nid_postfix(self);
}
static const char* APS5_VABI FutureErrorWhat_nid_no_patch(const LibcException::FutureErrorObject* self) {
    return LibcException::FutureErrorMessage(self->code.value);
}
static void CopyFutureError(LibcException::FutureErrorObject* self, const LibcException::FutureErrorObject* source) {
    *self = *source;
    if (source->message.capacity > 15) {
        const auto capacity = source->message.capacity;
        auto* storage = static_cast<char*>(_Znwm_nid_postfix(capacity + 1));
        std::memcpy(storage, source->message.pointer, source->message.size + 1);
        self->message.pointer = storage;
    }
}
[[noreturn]] static void APS5_VABI RaiseFutureError_nid_no_patch(const LibcException::FutureErrorObject* self) {
    auto* object = static_cast<LibcException::FutureErrorObject*>(__cxa_allocate_exception_nid_postfix(sizeof(LibcException::FutureErrorObject)));
    try {
        CopyFutureError(object, self);
    } catch (...) {
        __cxa_free_exception_nid_postfix(object);
        throw;
    }
    __cxa_throw_nid_postfix(object, reinterpret_cast<std::type_info*>(&_ZTISt12future_error_nid_postfix),
        reinterpret_cast<decltype(LibcException::Header::destructor)>(DestroyFutureError_nid_no_patch));
}
LibcException::FutureErrorVtable _ZTVSt12future_error_nid_postfix {
    0, &_ZTISt12future_error_nid_postfix,
    DestroyFutureError_nid_no_patch, DeleteFutureError_nid_no_patch, FutureErrorWhat_nid_no_patch, RaiseFutureError_nid_no_patch
};
[[noreturn]] void APS5_VABI _ZSt19_Throw_future_errorRKSt10error_code_nid_postfix(const LibcException::ErrorCode* code) {
    auto* object = static_cast<LibcException::FutureErrorObject*>(__cxa_allocate_exception_nid_postfix(sizeof(LibcException::FutureErrorObject)));
    object->vtable = &_ZTVSt12future_error_nid_postfix.destroy;
    object->message = {};
    object->message.capacity = 15;
    object->code = *code;
    __cxa_throw_nid_postfix(object, reinterpret_cast<std::type_info*>(&_ZTISt12future_error_nid_postfix),
        reinterpret_cast<decltype(LibcException::Header::destructor)>(DestroyFutureError_nid_no_patch));
}
[[noreturn]] void APS5_VABI _ZSt25_Rethrow_future_exceptionSt13exception_ptr_nid_postfix(GuestExceptionPointerArgument exception) {
    _ZSt17rethrow_exceptionNSt15__exception_ptr13exception_ptrE_nid_postfix(exception);
}
void APS5_VABI _ZNSt12future_errorD1Ev_nid_postfix(LibcException::FutureErrorObject* self) {
    DestroyFutureErrorString(&self->message);
}

}

namespace LibcException {
struct FilesystemErrorObject {
    SystemErrorObject base;
    unsigned char reserved[0x10];
    ErrorCode code;
    GuestLocale::String path1;
    GuestLocale::String path2;
};
static_assert(sizeof(FilesystemErrorObject) == 0x90 && offsetof(FilesystemErrorObject, base.code) == 16);
static_assert(offsetof(FilesystemErrorObject, code) == 0x30);
static_assert(offsetof(FilesystemErrorObject, path1) == 0x40 && offsetof(FilesystemErrorObject, path2) == 0x68);

GuestLocale::String CopyGuestString(const GuestLocale::String* source) {
    GuestLocale::String copy {};
    copy.capacity = 15;
    if (!source) return copy;
    const char* data = source->capacity > 15 ? source->pointer : source->buffer;
    char* target = copy.buffer;
    if (source->size > 15) {
        copy.capacity = source->size | 15;
        target = static_cast<char*>(GuestLocale::AllocateStringStorage(copy.capacity + 1));
        copy.pointer = target;
    }
    std::memcpy(target, data, source->size);
    target[source->size] = 0;
    copy.size = source->size;
    return copy;
}
std::string ErrorCodeMessage(const ErrorCode& code) {
    using Message = GuestLocale::String* (APS5_VABI *)(GuestLocale::String*, const CategoryObject*, int);
    const auto message = reinterpret_cast<Message>(const_cast<void*>(static_cast<const void* const*>(code.category->vtable)[3]));
    GuestLocale::String text {};
    message(&text, code.category, code.value);
    std::string result(text.capacity > 15 ? text.pointer : text.buffer, text.size);
    GuestLocale::ReleaseStringStorage(text);
    return result;
}
void DestroyFilesystemError(ExceptionObject* object) {
    auto* error = reinterpret_cast<FilesystemErrorObject*>(object);
    GuestLocale::ReleaseStringStorage(error->path2);
    GuestLocale::ReleaseStringStorage(error->path1);
    DestroyMessage(object);
}
static void APS5_VABI GuestDestroyFilesystemError_nid_no_patch(ExceptionObject* object) { DestroyFilesystemError(object); }
static void APS5_VABI GuestDeleteFilesystemError_nid_no_patch(ExceptionObject* object) { DestroyFilesystemError(object); _ZdlPv_nid_postfix(object); }
static void APS5_VABI DestroyThrownFilesystemError_nid_no_patch(void* object) { DestroyFilesystemError(static_cast<ExceptionObject*>(object)); }
const TypeRecord FilesystemErrorType {SingleTypeVtable + 2, "NSt10filesystem16filesystem_errorE", &_ZTISt12system_error_nid_postfix};
const ExceptionVtable FilesystemError {0, &FilesystemErrorType, GuestDestroyFilesystemError_nid_no_patch, GuestDeleteFilesystemError_nid_no_patch, GuestMessageWhat_nid_no_patch};
const TypeRecord SceV2FilesystemErrorType {SingleTypeVtable + 2, "NSt8__sce_v210filesystem16filesystem_errorE", &SceV2::SystemErrorType};
const ExceptionVtable SceV2FilesystemError {0, &SceV2FilesystemErrorType, GuestDestroyFilesystemError_nid_no_patch, GuestDeleteFilesystemError_nid_no_patch, GuestMessageWhat_nid_no_patch};

[[noreturn]] void ThrowFilesystemError(const ExceptionVtable& table, const char* message, const GuestLocale::String* path1, const GuestLocale::String* path2, ErrorCode code) {
    if (!message) throw std::invalid_argument("_Xfilesystem_error: null message");
    if (!code.category) throw std::invalid_argument("_Xfilesystem_error: null error category");
    std::string what = message;
    if (!what.empty()) what += ": ";
    what += ErrorCodeMessage(code);
    auto* object = static_cast<FilesystemErrorObject*>(__cxa_allocate_exception_nid_postfix(sizeof(FilesystemErrorObject)));
    *object = {};
    try {
        Construct(&object->base.base, table, what.c_str());
        object->base.code = code;
        object->code = code;
        object->path1 = CopyGuestString(path1);
        object->path2 = CopyGuestString(path2);
    } catch (...) {
        DestroyFilesystemError(&object->base.base);
        __cxa_free_exception_nid_postfix(object);
        throw;
    }
    __cxa_throw_nid_postfix(object, reinterpret_cast<std::type_info*>(const_cast<TypeRecord*>(table.type)),
        reinterpret_cast<decltype(Header::destructor)>(DestroyThrownFilesystemError_nid_no_patch));
}
}

extern "C" {
[[noreturn]] void APS5_VABI _ZNSt10filesystem18_Xfilesystem_errorEPKcSt10error_code_nid_postfix(const char* message, LibcException::ErrorCode code) {
    if (message == nullptr || code.category == nullptr) GuestFault_nid_no_patch(__func__);
    LibcException::ThrowFilesystemError(LibcException::FilesystemError, message, nullptr, nullptr, code);
}
[[noreturn]] void APS5_VABI _ZNSt10filesystem18_Xfilesystem_errorEPKcRKNS_4pathESt10error_code_nid_postfix(const char* message, const GuestLocale::String* path, LibcException::ErrorCode code) {
    if (message == nullptr || path == nullptr || code.category == nullptr) GuestFault_nid_no_patch(__func__);
    LibcException::ThrowFilesystemError(LibcException::FilesystemError, message, path, nullptr, code);
}
[[noreturn]] void FilesystemErrorTwoPaths_nid_no_patch(const char* message, const GuestLocale::String* path1, const GuestLocale::String* path2, LibcException::ErrorCode code) {
    if (!path1 || !path2) throw std::invalid_argument("_Xfilesystem_error: null path");
    LibcException::ThrowFilesystemError(LibcException::FilesystemError, message, path1, path2, code);
}
[[noreturn]] void APS5_VABI _ZNSt10filesystem18_Xfilesystem_errorEPKcRKNS_4pathES4_St10error_code_nid_postfix(const char* message, const GuestLocale::String* path1, const GuestLocale::String* path2, LibcException::ErrorCode code) {
    if (message == nullptr || path1 == nullptr || path2 == nullptr || code.category == nullptr) GuestFault_nid_no_patch(__func__);
    FilesystemErrorTwoPaths_nid_no_patch(message, path1, path2, code);
}
[[noreturn]] void APS5_VABI _ZNSt8__sce_v210filesystem18_Xfilesystem_errorEPKcNS_10error_codeE_nid_postfix(const char* message, LibcException::ErrorCode code) {
    LibcException::ThrowFilesystemError(LibcException::SceV2FilesystemError, message, nullptr, nullptr, code);
}
[[noreturn]] void APS5_VABI _ZNSt8__sce_v210filesystem18_Xfilesystem_errorEPKcRKNS0_4pathENS_10error_codeE_nid_postfix(const char* message, const GuestLocale::String* path, LibcException::ErrorCode code) {
    if (!path) throw std::invalid_argument("_Xfilesystem_error: null path");
    LibcException::ThrowFilesystemError(LibcException::SceV2FilesystemError, message, path, nullptr, code);
}
[[noreturn]] void APS5_VABI _ZNSt8__sce_v210filesystem18_Xfilesystem_errorEPKcRKNS0_4pathES5_NS_10error_codeE_nid_postfix(const char* message, const GuestLocale::String* path1, const GuestLocale::String* path2, LibcException::ErrorCode code) {
    if (!path1 || !path2) throw std::invalid_argument("_Xfilesystem_error: null path");
    LibcException::ThrowFilesystemError(LibcException::SceV2FilesystemError, message, path1, path2, code);
}
}
