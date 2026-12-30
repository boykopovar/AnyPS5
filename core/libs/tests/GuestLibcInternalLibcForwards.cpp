#include "prx/libSceLibcInternal/include/Api.hpp"
#include "prx/libSceLibcInternal/include/InventoryExports.hpp"
#include "prx/libSceLibcInternal/include/RecoveredInventory.hpp"
#include "prx/libkernel/Pthread/include/Mutex.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>

struct TypeRecord { const void* vtable; const char* name; const TypeRecord* base; };

using GuestWhat = const char* (APS5_VABI *)(const LibcException::ExceptionObject*);
using GuestName = const char* (APS5_VABI *)(const LibcException::CategoryObject*);
using Thrower = void (APS5_VABI *)(const void*);

extern "C" {
extern const TypeRecord _ZTISt9exception_nid_postfix;
extern const TypeRecord _ZTISt11logic_error_nid_postfix;
extern const TypeRecord _ZTISt13runtime_error_nid_postfix;
extern const TypeRecord _ZTISt14overflow_error_nid_postfix;
extern const TypeRecord _ZTISt12system_error_nid_postfix;
extern const void* const _ZTVSt18bad_variant_access_nid_postfix[5];

void APS5_VABI SceV2Catch(Thrower thrower, const void* argument);
int APS5_VABI _new_setup_nid_no_patch(const void* table);
[[noreturn]] void APS5_VABI sceLibcInternalPending4_123_nid_no_patch(const char* message, const GuestLocale::String* path1,
    const GuestLocale::String* path2, LibcException::ErrorCode code);

const void* SceV2CatchType = nullptr;
const void* SceV2OtherType = nullptr;
int SceV2Selector = 0;
}

namespace {

unsigned failures = 0;
unsigned releases = 0;
void* lastReleased = nullptr;
std::string caughtType;
std::string caughtWhat;

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "FAIL: %s\n", message);
    ++failures;
}

void* APS5_VABI TestAllocate(std::size_t size) { return std::malloc(size); }
void APS5_VABI TestFree(void* pointer) {
    ++releases;
    lastReleased = pointer;
    std::free(pointer);
}
void* APS5_VABI TestCalloc(std::size_t count, std::size_t size) { return std::calloc(count, size); }
void* APS5_VABI TestReallocate(void* pointer, std::size_t size) { return std::realloc(pointer, size); }
void* APS5_VABI TestAlign(std::size_t, std::size_t size) { return std::malloc(size); }
void* APS5_VABI TestRealign(void* pointer, std::size_t size, std::size_t) { return std::realloc(pointer, size); }
int APS5_VABI TestPosixAlign(void** pointer, std::size_t, std::size_t size) {
    *pointer = std::malloc(size);
    return *pointer ? 0 : 12;
}

using Destructor = void (APS5_VABI*)(void*);

const char* CategoryName(const LibcException::CategoryObject* category) {
    const auto* vtable = static_cast<const void* const*>(category->vtable);
    return reinterpret_cast<GuestName>(const_cast<void*>(vtable[2]))(category);
}

void CheckDeletingDestructor(Destructor destructor, const LibcException::CategoryObject* singleton, const char* label) {
    auto* object = static_cast<LibcException::CategoryObject*>(_Znwm_nid_postfix(sizeof(LibcException::CategoryObject)));
    object->vtable = singleton->vtable;
    releases = 0;
    lastReleased = nullptr;
    destructor(object);
    Require(releases == 1 && lastReleased == object, label);
}

void CheckCompleteDestructor(Destructor destructor, const LibcException::CategoryObject* singleton, const char* name, const char* label) {
    LibcException::CategoryObject object{singleton->vtable};
    releases = 0;
    destructor(&object);
    Require(releases == 0 && object.vtable == singleton->vtable, label);
    destructor(const_cast<LibcException::CategoryObject*>(singleton));
    Require(releases == 0 && std::strcmp(CategoryName(singleton), name) == 0, label);
}

void CheckCategories() {
    CheckDeletingDestructor(&sceLibcInternalFutureErrorCategoryDeletingDestructor_nid_no_patch,
        _ZSt15future_categoryv_nid_postfix(), "_Future_error_category D0 releases the object");
    CheckDeletingDestructor(&sceLibcInternalSystemErrorCategoryDeletingDestructor_nid_no_patch,
        _ZSt15system_categoryv_nid_postfix(), "_System_error_category D0 releases the object");
    CheckCompleteDestructor(&sceLibcInternalSystemErrorCategoryDestructor_nid_no_patch,
        _ZSt15system_categoryv_nid_postfix(), "system", "_System_error_category D1 frees nothing");
    CheckCompleteDestructor(&sceLibcInternalGenericErrorCategoryDestructor_nid_no_patch,
        _ZSt16generic_categoryv_nid_postfix(), "generic", "_Generic_error_category D1 frees nothing");
    CheckDeletingDestructor(&_ZNSt23_Generic_error_categoryD0Ev_nid_postfix,
        _ZSt16generic_categoryv_nid_postfix(), "_Generic_error_category D0 releases the object");
    CheckCompleteDestructor(&_ZNSt22_Future_error_categoryD1Ev_nid_postfix,
        _ZSt15future_categoryv_nid_postfix(), "future", "_Future_error_category D1 frees nothing");
}

void CheckBadVariantAccess() {
    const void* vtable = &_ZTVSt18bad_variant_access_nid_postfix[2];
    LibcException::ExceptionObject object{vtable, nullptr};
    releases = 0;
    _ZNSt18bad_variant_accessD1Ev_nid_postfix(&object);
    Require(releases == 0 && object.vtable == vtable, "bad_variant_access D1 frees nothing");

    auto* allocated = static_cast<LibcException::ExceptionObject*>(_Znwm_nid_postfix(sizeof(void*)));
    allocated->vtable = vtable;
    releases = 0;
    lastReleased = nullptr;
    _ZNSt18bad_variant_accessD0Ev_nid_postfix(allocated);
    Require(releases == 1 && lastReleased == allocated, "bad_variant_access D0 releases the object through operator delete");
}

void CheckBadException() {
    auto* allocated = static_cast<LibcException::ExceptionObject*>(_Znwm_nid_postfix(sizeof(void*)));
    allocated->vtable = &_ZTVSt18bad_variant_access_nid_postfix[2];
    releases = 0;
    lastReleased = nullptr;
    _ZNSt13bad_exceptionD0Ev_nid_postfix(allocated);
    Require(releases == 1 && lastReleased == allocated, "bad_exception D0 releases the object through operator delete");
}

void CheckFacetDeletingDestructors() {
    using Destructor = void (APS5_VABI *)(void*);
    const std::array<std::pair<Destructor, const char*>, 8> destructors{{
        {_ZNSt7collateIwED0Ev_nid_no_patch, "collate<wchar_t> D0 releases the facet through operator delete"},
        {_ZNSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEED0Ev_nid_no_patch, "num_get<char> D0 releases the facet through operator delete"},
        {_ZNSt7num_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEED0Ev_nid_no_patch, "num_get<wchar_t> D0 releases the facet through operator delete"},
        {_ZNSt7num_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEED0Ev_nid_no_patch, "num_put<char> D0 releases the facet through operator delete"},
        {_ZNSt7num_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEED0Ev_nid_no_patch, "num_put<wchar_t> D0 releases the facet through operator delete"},
        {_ZNSt9money_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEED0Ev_nid_no_patch, "money_get<char> D0 releases the facet through operator delete"},
        {_ZNSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEED0Ev_nid_no_patch, "money_get<wchar_t> D0 releases the facet through operator delete"},
        {_ZNSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEED0Ev_nid_no_patch, "money_put<char> D0 releases the facet through operator delete"},
    }};
    for (const auto& [destructor, label] : destructors) {
        void* allocated = _Znwm_nid_postfix(16);
        releases = 0;
        lastReleased = nullptr;
        destructor(allocated);
        Require(releases == 1 && lastReleased == allocated, label);
    }
}

TypeRecord Named(const char* name) {
    return {_ZTISt9exception_nid_postfix.vtable, name, nullptr};
}

void APS5_VABI ThrowOverflow(const void* message) {
    sceLibcInternalXoverflowError_nid_no_patch(static_cast<const char*>(message));
}

void CatchOverflow(const char* message, const void* catchType, const void* otherType, const char* expected, const char* label) {
    SceV2CatchType = catchType;
    SceV2OtherType = otherType;
    SceV2Selector = 0;
    caughtType.clear();
    caughtWhat.clear();
    SceV2Catch(ThrowOverflow, message);
    Require(SceV2Selector == 2, label);
    Require(caughtType == "St14overflow_error", label);
    Require(caughtWhat == expected, label);
}

struct CrtSetupTable {
    std::uint64_t size;
    std::uintptr_t unknown;
    std::uintptr_t primary[8];
    std::uintptr_t extended[4];
    std::uintptr_t trailing[10];
};

void CheckNewSetup() {
    CrtSetupTable table{};
    Require(_new_setup_nid_no_patch(nullptr) == 0, "_new_setup accepts a null table");
    table.size = 0x4f;
    Require(_new_setup_nid_no_patch(&table) == 1, "_new_setup refuses a table shorter than 0x50 bytes");
    table.size = 0x50;
    Require(_new_setup_nid_no_patch(&table) == 0, "_new_setup accepts a table without slots");
    table.primary[0] = 0x1000;
    Require(_new_setup_nid_no_patch(&table) == 1, "_new_setup refuses a partly filled slot group");
}

GuestLocale::String ShortGuestString(const char* text) {
    GuestLocale::String string{};
    string.size = std::strlen(text);
    string.capacity = 15;
    std::memcpy(string.buffer, text, string.size + 1);
    return string;
}

void APS5_VABI ThrowFilesystemErrorTwoPaths(const void* argument) {
    const auto* paths = static_cast<const GuestLocale::String*>(argument);
    sceLibcInternalPending4_123_nid_no_patch("copy_file", &paths[0], &paths[1], {0, 17, _ZSt16generic_categoryv_nid_postfix()});
}

void CheckFilesystemErrorTwoPaths() {
    const GuestLocale::String paths[2]{ShortGuestString("from"), ShortGuestString("to")};
    SceV2CatchType = &_ZTISt12system_error_nid_postfix;
    SceV2OtherType = &_ZTISt14overflow_error_nid_postfix;
    SceV2Selector = 0;
    caughtType.clear();
    SceV2Catch(ThrowFilesystemErrorTwoPaths, paths);
    Require(SceV2Selector == 2, "filesystem::_Xfilesystem_error with two paths throws a std::system_error");
    Require(caughtType == "NSt10filesystem16filesystem_errorE", "filesystem::_Xfilesystem_error with two paths throws a filesystem_error");

    const auto faults = [&](const char* message, const GuestLocale::String* first, const GuestLocale::String* second, LibcException::ErrorCode code) {
        try {
            sceLibcInternalPending4_123_nid_no_patch(message, first, second, code);
        } catch (const std::runtime_error& error) {
            const char* text = error.what();
            constexpr const char* name = "sceLibcInternalPending4_123_nid_no_patch";
            return std::strncmp(text, name, std::strlen(name)) == 0 && std::strstr(text, "faults on") != nullptr;
        }
        return false;
    };
    const LibcException::ErrorCode code{0, 17, _ZSt16generic_categoryv_nid_postfix()};
    Require(faults(nullptr, &paths[0], &paths[1], code), "filesystem::_Xfilesystem_error with a null message faults like libc");
    Require(faults("copy_file", nullptr, &paths[1], code), "filesystem::_Xfilesystem_error with a null first path faults like libc");
    Require(faults("copy_file", &paths[0], nullptr, code), "filesystem::_Xfilesystem_error with a null second path faults like libc");
    Require(faults("copy_file", &paths[0], &paths[1], {0, 17, nullptr}), "filesystem::_Xfilesystem_error with a null error category faults like libc");
}

void CheckOverflow() {
    const TypeRecord versioned = Named("NSt8__sce_v214overflow_errorE");
    CatchOverflow("value too large", &_ZTISt14overflow_error_nid_postfix, &versioned, "value too large",
        "_Xoverflow_error throws std::overflow_error, not the __sce_v2 type");
    CatchOverflow("runtime", &_ZTISt13runtime_error_nid_postfix, &_ZTISt11logic_error_nid_postfix, "runtime",
        "_Xoverflow_error is a runtime_error and not a logic_error");
    CatchOverflow(nullptr, &_ZTISt9exception_nid_postfix, &versioned, "", "_Xoverflow_error takes a null message");
}

constexpr int success = 0;
constexpr int busy = 3;
constexpr int plain = 0x01;
constexpr int recursive = 0x100;

int InitWithOverride(PthreadMutex* mutex, int type, const char* name) {
    return _ZNSt8__sce_v236_Mtx_init_with_default_name_overrideEPP13pthread_mutexiPKc_nid_postfix(reinterpret_cast<void**>(mutex), type, name);
}

void CheckErrno() {
    int* const slot = _Geterrno_nid_postfix();
    Require(slot != nullptr && slot == __error_nid_postfix(), "_Geterrno returns the libc errno slot");
    Require(_Geterrno_nid_postfix() == slot, "_Geterrno returns the same slot on one thread");
    *__error_nid_postfix() = 34;
    Require(*_Geterrno_nid_postfix() == 34, "_Geterrno reads what libc stored");
    *_Geterrno_nid_postfix() = 22;
    Require(*__error_nid_postfix() == 22, "libc reads what was stored through _Geterrno");
    int* other = nullptr;
    int otherValue = -1;
    bool otherMatches = false;
    std::thread worker([&] {
        other = _Geterrno_nid_postfix();
        otherMatches = other == __error_nid_postfix();
        *other = 5;
        otherValue = *__error_nid_postfix();
    });
    worker.join();
    Require(other != nullptr && other != slot && otherMatches && otherValue == 5, "_Geterrno gives each thread its own slot");
    Require(*_Geterrno_nid_postfix() == 22, "another thread's store leaves this thread's errno alone");
    *slot = 0;
}

void CheckMutex() {
    PthreadMutex named = reinterpret_cast<PthreadMutex>(std::uintptr_t{1});
    Require(InitWithOverride(&named, plain, "override") == success && named != nullptr, "the override creates a mutex");
    Require(_ZNSt8__sce_v29_Mtx_lockEPP13pthread_mutex_nid_postfix(reinterpret_cast<void**>(&named)) == success, "the mutex locks");
    Require(_ZNSt8__sce_v29_Mtx_lockEPP13pthread_mutex_nid_postfix(reinterpret_cast<void**>(&named)) == busy, "a plain mutex reports a relock as busy");
    Require(_ZNSt8__sce_v211_Mtx_unlockEPP13pthread_mutex_nid_postfix(reinterpret_cast<void**>(&named)) == success, "the mutex unlocks");
    Require(scePthreadMutexLock(&named) == 0, "the handle is a libkernel pthread mutex");
    Require(scePthreadMutexUnlock(&named) == 0, "libkernel unlocks the handle");
    Require(_ZNSt8__sce_v212_Mtx_destroyEPP13pthread_mutex_nid_postfix(reinterpret_cast<void**>(&named)) == success, "the mutex is destroyed");

    PthreadMutex nested = nullptr;
    Require(InitWithOverride(&nested, plain | recursive, nullptr) == success && nested != nullptr, "a null name creates a recursive mutex");
    Require(_ZNSt8__sce_v29_Mtx_lockEPP13pthread_mutex_nid_postfix(reinterpret_cast<void**>(&nested)) == success, "the recursive mutex locks");
    Require(_ZNSt8__sce_v212_Mtx_trylockEPP13pthread_mutex_nid_postfix(reinterpret_cast<void**>(&nested)) == success, "the recursive mutex relocks");
    Require(_ZNSt8__sce_v211_Mtx_unlockEPP13pthread_mutex_nid_postfix(reinterpret_cast<void**>(&nested)) == success, "the first unlock succeeds");
    Require(_ZNSt8__sce_v211_Mtx_unlockEPP13pthread_mutex_nid_postfix(reinterpret_cast<void**>(&nested)) == success, "the second unlock succeeds");
    Require(_ZNSt8__sce_v212_Mtx_destroyEPP13pthread_mutex_nid_postfix(reinterpret_cast<void**>(&nested)) == success, "the recursive mutex is destroyed");

    PthreadMutex empty = nullptr;
    Require(InitWithOverride(&empty, plain, "") == success && empty != nullptr, "an empty name creates a mutex");
    Require(_ZNSt8__sce_v212_Mtx_destroyEPP13pthread_mutex_nid_postfix(reinterpret_cast<void**>(&empty)) == success, "the unnamed mutex is destroyed");
}

}

extern "C" void APS5_VABI SceV2Inspect(void* object) {
    const auto* exception = static_cast<const LibcException::ExceptionObject*>(object);
    const auto* vtable = static_cast<const void* const*>(exception->vtable);
    caughtType = static_cast<const TypeRecord*>(vtable[-1])->name;
    caughtWhat = reinterpret_cast<GuestWhat>(const_cast<void*>(vtable[2]))(exception);
}

int main() {
    const std::array<void*, 10> api{
        reinterpret_cast<void*>(&TestAllocate), reinterpret_cast<void*>(&TestFree),
        reinterpret_cast<void*>(&TestCalloc), reinterpret_cast<void*>(&TestReallocate),
        reinterpret_cast<void*>(&TestAlign), reinterpret_cast<void*>(&TestRealign),
        reinterpret_cast<void*>(&TestPosixAlign), nullptr, nullptr, nullptr};
    ApplicationHeapRegister_nid_no_patch(api.data());

    CheckCategories();
    CheckBadVariantAccess();
    CheckBadException();
    CheckFacetDeletingDestructors();
    CheckOverflow();
    CheckMutex();
    CheckErrno();
    CheckNewSetup();
    CheckFilesystemErrorTwoPaths();

    if (failures != 0) return 1;
    std::puts("libc internal libc forward checks passed");
    return 0;
}
