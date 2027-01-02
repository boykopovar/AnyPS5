#include "prx/libc/include/LibcxxFilesystem.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/LibcxxWeakCount.hpp"
#include "prx/libc/include/exceptions/Runtime.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstring>
#include <new>
#include <string>
#include <typeinfo>
#include <utility>

namespace LibcException {
struct TypeInfoVtable;
}

extern "C" {
extern LibcException::TypeInfoVtable _ZTVN10__cxxabiv120__si_class_type_infoE_nid_postfix;
}

using LibcxxFilesystem::GrowCapacity;
using LibcxxFilesystem::RecommendCapacity;

namespace {

constexpr std::uint64_t ShortCapacity = 22;
constexpr std::uint64_t AllocationAlignment = 16;
constexpr std::size_t CurrentDirectoryCapacity = 1024;

using StringBytes = std::array<char, 24>;

bool IsLong(const StringBytes& descriptor) {
    return (static_cast<unsigned char>(descriptor[0]) & 1u) != 0u;
}

char* LongData(const StringBytes& descriptor) {
    std::uint64_t address = 0;
    std::memcpy(&address, descriptor.data() + 16, sizeof(address));
    return reinterpret_cast<char*>(static_cast<std::uintptr_t>(address));
}

StringBytes MakeString(const std::string& text, std::uint64_t capacity) {
    StringBytes descriptor{};
    if (capacity == ShortCapacity) {
        descriptor[0] = static_cast<char>(text.size() << 1u);
        std::memcpy(descriptor.data() + 1, text.data(), text.size());
        return descriptor;
    }
    const std::uint64_t allocation = capacity + 1;
    auto* data = static_cast<char*>(_Znwm_nid_postfix(allocation));
    std::memcpy(data, text.c_str(), text.size() + 1);
    const std::uint64_t flags = allocation | 1u;
    const std::uint64_t size = text.size();
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(data));
    std::memcpy(descriptor.data(), &flags, sizeof(flags));
    std::memcpy(descriptor.data() + 8, &size, sizeof(size));
    std::memcpy(descriptor.data() + 16, &address, sizeof(address));
    return descriptor;
}

void ReleaseString(const StringBytes& descriptor) {
    if (IsLong(descriptor)) _ZdlPv_nid_postfix(LongData(descriptor));
}

struct ErrorStorage {
    StringBytes path1;
    StringBytes path2;
    StringBytes what;
};

struct ErrorControl {
    LibcxxWeakCount count;
    ErrorStorage storage;
};

struct FilesystemErrorObject {
    LibcException::LibcxxSystemErrorObject base;
    ErrorStorage* storage;
    ErrorControl* control;
};

static_assert(offsetof(ErrorControl, storage) == 24);
static_assert(sizeof(ErrorControl) == 96);
static_assert(offsetof(FilesystemErrorObject, storage) == 32);
static_assert(sizeof(FilesystemErrorObject) == 48);

struct ControlVtable {
    std::ptrdiff_t offset;
    const LibcException::TypeRecord* type;
    void (APS5_VABI* destroy)(ErrorControl*);
    void (APS5_VABI* deleteObject)(ErrorControl*);
    void (APS5_VABI* onZeroShared)(ErrorControl*);
    const void* (APS5_VABI* deleter)(const void*, const std::type_info*);
    void (APS5_VABI* onZeroSharedWeak)(ErrorControl*);
};

const void* const* SingleTypeVptr() {
    return reinterpret_cast<const void* const*>(&_ZTVN10__cxxabiv120__si_class_type_infoE_nid_postfix) + 2;
}

void APS5_VABI DestroyControl(ErrorControl* self) {
    _ZNSt3__119__shared_weak_countD2Ev_nid_postfix(self);
}

void APS5_VABI DeleteControl(ErrorControl* self) {
    DestroyControl(self);
    _ZdlPv_nid_postfix(self);
}

void APS5_VABI DestroyStorage(ErrorControl* self) {
    ReleaseString(self->storage.what);
    ReleaseString(self->storage.path2);
    ReleaseString(self->storage.path1);
}

void APS5_VABI FreeControl(ErrorControl* self) {
    _ZdlPv_nid_postfix(self);
}

const LibcException::TypeRecord controlType{
    SingleTypeVptr(),
    "NSt3__120__shared_ptr_emplaceINS_4__fs10filesystem16filesystem_error8_StorageENS_9allocatorIS4_EEEE",
    reinterpret_cast<const LibcException::TypeRecord*>(&_ZTINSt3__119__shared_weak_countE_nid_postfix),
};

const ControlVtable controlVtable{
    0, &controlType, DestroyControl, DeleteControl, DestroyStorage,
    _ZNKSt3__119__shared_weak_count13__get_deleterERKSt9type_info_nid_postfix, FreeControl,
};

void APS5_VABI DestroyFilesystemError(LibcException::ExceptionObject* self) {
    auto* const error = reinterpret_cast<FilesystemErrorObject*>(self);
    auto* const control = error->control;
    if (control != nullptr &&
        std::atomic_ref<std::uint64_t>(control->count.sharedOwners).fetch_sub(1, std::memory_order_acq_rel) == 0) {
        controlVtable.onZeroShared(control);
        _ZNSt3__119__shared_weak_count14__release_weakEv_nid_postfix(&control->count);
    }
    _ZNSt3__112system_errorD2Ev_nid_postfix(&error->base);
}

void APS5_VABI DeleteFilesystemError(LibcException::ExceptionObject* self) {
    DestroyFilesystemError(self);
    _ZdlPv_nid_postfix(self);
}

const char* APS5_VABI FilesystemErrorWhat(const LibcException::ExceptionObject* self) {
    const auto& what = reinterpret_cast<const FilesystemErrorObject*>(self)->storage->what;
    return IsLong(what) ? LongData(what) : what.data() + 1;
}

const LibcException::TypeRecord filesystemErrorType{
    SingleTypeVptr(), "NSt3__14__fs10filesystem16filesystem_errorE", &_ZTINSt3__112system_errorE_nid_postfix,
};

const LibcException::ExceptionVtable filesystemErrorVtable{
    0, &filesystemErrorType, DestroyFilesystemError, DeleteFilesystemError, FilesystemErrorWhat,
};

void DiscardFilesystemError(FilesystemErrorObject* object, bool constructed) {
    if (constructed) DestroyFilesystemError(&object->base.base);
    __cxa_free_exception_nid_postfix(object);
}

[[noreturn]] void ThrowFilesystemError(int value, const std::string& description, const std::string* path1, const std::string* path2) {
    const LibcException::LibcxxErrorCode code{value, 0, _ZNSt3__116generic_categoryEv_nid_postfix()};
    auto* const object = static_cast<FilesystemErrorObject*>(__cxa_allocate_exception_nid_postfix(sizeof(FilesystemErrorObject)));
    bool constructed = false;
    try {
        _ZNSt3__112system_errorC2ENS_10error_codeEPKc_nid_postfix(&object->base, code, description.c_str());
        object->base.base.vtable = &filesystemErrorVtable.destroy;
        object->storage = nullptr;
        object->control = nullptr;
        constructed = true;
        auto* const control = static_cast<ErrorControl*>(_Znwm_nid_postfix(sizeof(ErrorControl)));
        control->count = {&controlVtable.destroy, 0, 0};
        control->storage = {};
        object->storage = &control->storage;
        object->control = control;
        auto what = std::string("filesystem error: ") + object->base.base.message;
        if (path1 != nullptr) {
            control->storage.path1 = MakeString(*path1, RecommendCapacity(path1->size()));
            what += std::string(" [\"") + path1->c_str() + "\"]";
        }
        if (path2 != nullptr) {
            control->storage.path2 = MakeString(*path2, RecommendCapacity(path2->size()));
            what += std::string(" [\"") + path2->c_str() + "\"]";
        }
        control->storage.what = MakeString(what, what.size() <= ShortCapacity ? ShortCapacity : GrowCapacity(ShortCapacity, what.size()));
    } catch (const std::bad_alloc&) {
        DiscardFilesystemError(object, constructed);
        _ZNSt8__sce_v211_Xbad_allocEv_nid_postfix();
    } catch (...) {
        DiscardFilesystemError(object, constructed);
        throw;
    }
    __cxa_throw_nid_postfix(object, reinterpret_cast<std::type_info*>(const_cast<LibcException::TypeRecord*>(&filesystemErrorType)),
        reinterpret_cast<void (*)(void*)>(DestroyFilesystemError));
}

void WriteError(const char* caller, void* error, int value, const LibcException::CategoryObject* category) {
    auto* bytes = static_cast<unsigned char*>(error);
    if (!GuestCopyOut_nid_no_patch(bytes + offsetof(LibcException::LibcxxErrorCode, value), &value, sizeof(value)) ||
        !GuestCopyOut_nid_no_patch(bytes + offsetof(LibcException::LibcxxErrorCode, category), &category, sizeof(category))) {
        GuestFault_nid_no_patch(caller);
    }
}

}

namespace LibcxxFilesystem {

std::uint64_t RecommendCapacity(std::uint64_t size) {
    if (size <= ShortCapacity) return ShortCapacity;
    return ((size + AllocationAlignment) & ~(AllocationAlignment - 1)) - 1;
}

std::uint64_t GrowCapacity(std::uint64_t capacity, std::uint64_t required) {
    return RecommendCapacity(std::max(required, 2 * capacity));
}

PathText ReadPath(const void* path, const char* caller) {
    StringBytes descriptor{};
    if (!GuestCopyIn_nid_no_patch(descriptor.data(), path, descriptor.size())) GuestFault_nid_no_patch(caller);
    const auto flags = static_cast<unsigned char>(descriptor[0]);
    if ((flags & 1u) == 0u) {
        const std::uint64_t size = flags >> 1u;
        if (size > ShortCapacity) _ZSt18_Xinvalid_argumentPKc_nid_postfix("libc++ filesystem: invalid short path");
        return {std::string(descriptor.data() + 1, size), static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(path)) + 1};
    }
    std::uint64_t capacity = 0;
    std::uint64_t size = 0;
    std::uint64_t address = 0;
    std::memcpy(&capacity, descriptor.data(), sizeof(capacity));
    std::memcpy(&size, descriptor.data() + 8, sizeof(size));
    std::memcpy(&address, descriptor.data() + 16, sizeof(address));
    if (address == 0 || address > UINTPTR_MAX || size >= UINTPTR_MAX - address || size >= (capacity & ~std::uint64_t{1})) {
        _ZSt18_Xinvalid_argumentPKc_nid_postfix("libc++ filesystem: invalid long path");
    }
    std::string text(size, '\0');
    if (!GuestCopyIn_nid_no_patch(text.data(), reinterpret_cast<const void*>(static_cast<std::uintptr_t>(address)), size)) {
        GuestFault_nid_no_patch(caller);
    }
    return {std::move(text), address};
}

void ReleasePath(const void* path) {
    StringBytes descriptor{};
    std::memcpy(descriptor.data(), path, descriptor.size());
    ReleaseString(descriptor);
}

void WritePath(void* result, const std::string& text, std::uint64_t capacity, const char* caller) {
    const auto descriptor = MakeString(text, capacity);
    if (!GuestCopyOut_nid_no_patch(result, descriptor.data(), descriptor.size())) {
        ReleaseString(descriptor);
        GuestFault_nid_no_patch(caller);
    }
}

bool CurrentDirectory(std::string& current) {
    std::array<char, CurrentDirectoryCapacity> buffer{};
    if (getcwd_nid_postfix(buffer.data(), buffer.size()) == nullptr) return false;
    current = buffer.data();
    return true;
}

ErrorReporter::ErrorReporter(const char* caller, const char* operation, void* error, const std::string* path1, const std::string* path2)
    : caller(caller), operation(operation), error(error), path1(path1), path2(path2) {
    if (error != nullptr) WriteError(caller, error, 0, &LibcException::Libcxx::SystemCategory);
}

void ErrorReporter::Report(int value, const char* detail) const {
    if (error != nullptr) {
        WriteError(caller, error, value, _ZNSt3__116generic_categoryEv_nid_postfix());
        return;
    }
    auto description = std::string("in ") + operation;
    if (detail != nullptr) description += std::string(": ") + detail;
    ThrowFilesystemError(value, description, path1, path2);
}

}
