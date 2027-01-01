#include "prx/libc/include/exceptions/Unwind.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/exceptions/Runtime.hpp"
#include "prx/libc/include/RunReport.hpp"
#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <exception>
#include <limits>
#include <stdexcept>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#include <unistd.h>
#endif

#if defined(__linux__) && defined(__x86_64__)
namespace LibcCrashReport {
void TerminateStack() noexcept;
}
#endif

#ifdef __APPLE__
namespace {

[[maybe_unused]] const bool hostRefstringPrepared = [] {
    const int saved = errno;
    {
        const std::runtime_error prepared("");
    }
    errno = saved;
    return true;
}();

}
#endif

namespace __cxxabiv1 {
struct __class_type_info::__upcast_result {
    const void* dst_ptr;
    __sub_kind part2dst;
    int src_details;
    const __class_type_info* base_type;
};
struct __class_type_info::__dyncast_result {
    const void* dst_ptr;
    __sub_kind whole2dst;
    __sub_kind whole2src;
    __sub_kind dst2src;
    int whole_details;
};
}

namespace LibcException {

// Writes straight to the stderr handle: terminate paths must not wait on the CRT stream lock,
// which another (possibly suspended) thread may hold.
static void RawWrite(const char* data, std::size_t size) {
#ifdef _WIN32
    const HANDLE handle = GetStdHandle(STD_ERROR_HANDLE);
    while (size != 0) {
        DWORD written = 0;
        const auto chunk = static_cast<DWORD>(std::min<std::size_t>(size, std::numeric_limits<DWORD>::max()));
        if (!WriteFile(handle, data, chunk, &written, nullptr) || written == 0) return;
        data += written;
        size -= written;
    }
#else
    const int kept = HostStandardError_nid_no_patch();
    const int descriptor = kept >= 0 ? kept : STDERR_FILENO;
    while (size != 0) {
        const auto written = ::write(descriptor, data, size);
        if (written < 0 && errno == EINTR) continue;
        if (written <= 0) return;
        data += written;
        size -= static_cast<std::size_t>(written);
    }
#endif
}

static void RawLog(const char* format, ...) {
    char buffer[1024];
    va_list args;
    va_start(args, format);
    int length = std::vsnprintf(buffer, sizeof(buffer), format, args);
    va_end(args);
    if (length <= 0) return;
    if (length > static_cast<int>(sizeof(buffer)) - 1) length = sizeof(buffer) - 1;
    RawWrite(buffer, static_cast<std::size_t>(length));
}

#ifdef __APPLE__
static const char* HostCaughtWhat() {
    try {
        if (const auto current = std::current_exception()) std::rethrow_exception(current);
    } catch (const std::exception& exception) {
        return exception.what();
    } catch (...) {
    }
    return nullptr;
}
#endif

const char* CaughtWhat(const char** typeName) {
#ifdef __APPLE__
    if (!globals.caught) return HostCaughtWhat();
#endif
    if (!globals.caught || !Native(globals.caught->unwind.exception_class)) return nullptr;
    Header* primary = Primary(globals.caught);
    if (typeName != nullptr) *typeName = primary->type ? primary->type->name() : nullptr;
    void* exception = primary->adjusted;
    if (!exception || !primary->type || !Match(&typeid(std::exception), primary->type, exception)) return nullptr;
    struct VtableLayout { std::ptrdiff_t offset; const void* type; void (*destroy)(void*); void (*del)(void*); const char* (*whatFn)(const void*); };
    const void* vtable = *static_cast<const void* const*>(exception);
    auto* layout = reinterpret_cast<const VtableLayout*>(static_cast<const char*>(vtable) - offsetof(VtableLayout, destroy));
#ifdef _WIN32
    if (!primary->_pad) {
        using GuestWhat = const char* (APS5_VABI *)(const void*);
        return reinterpret_cast<GuestWhat>(layout->whatFn)(exception);
    }
#endif
    return layout->whatFn(exception);
}

[[noreturn]] static void DefaultTerminate() {
#if defined(__linux__) && defined(__x86_64__)
    LibcCrashReport::TerminateStack();
#endif
    if (globals.caught && Native(globals.caught->unwind.exception_class)) {
        const char* typeName = nullptr;
        const char* what = CaughtWhat(&typeName);
        int status = 0;
        char* demangled = abi::__cxa_demangle(typeName, nullptr, nullptr, &status);
        const char* displayName = (status == 0 && demangled) ? demangled : typeName;
        if (what) {
            RawLog("terminate called after throwing an instance of '%s'\n  what():  ", displayName);
            RawWrite(what, std::strlen(what));
            RawWrite("\n", 1);
        } else
            RawLog("terminate called after throwing an instance of '%s'\n", displayName);
        std::free(demangled);
    } else {
        RawLog("terminate called without an active exception\n");
    }
    std::abort();
}

inline std::atomic<void(*)()> terminateHandler {DefaultTerminate};
[[noreturn]] void InvokeTerminate(void (*handler)()) {
    const bool runtimeHandler = handler == nullptr || handler == DefaultTerminate || handler == std::abort;
#if defined(__linux__) && defined(__x86_64__)
    if (handler != DefaultTerminate) LibcCrashReport::TerminateStack();
#endif
    if (runtimeHandler) LibcRunReportTerminate_nid_no_patch(CaughtWhat(nullptr));
    try { if (handler) handler(); } catch (...) {}
    if (!runtimeHandler) LibcRunReportTerminate_nid_no_patch(CaughtWhat(nullptr));
    std::abort();
}
[[noreturn]] void Terminate() { InvokeTerminate(terminateHandler.load(std::memory_order_acquire)); }

#ifdef __APPLE__
static void (*hostTerminate)() = nullptr;

[[noreturn]] static void TerminateFromHost() {
    const auto handler = terminateHandler.load(std::memory_order_acquire);
    if (handler == DefaultTerminate && !globals.caught && hostTerminate != nullptr) {
        LibcRunReportTerminate_nid_no_patch(CaughtWhat(nullptr));
        hostTerminate();
    }
    InvokeTerminate(handler);
}

[[maybe_unused]] static const bool hostTerminateInstalled = [] {
    hostTerminate = std::set_terminate(TerminateFromHost);
    return true;
}();
#endif

_Unwind_Exception* UnwindOf(Header* header) {
    return Native(header->unwind.exception_class) ? &header->unwind : reinterpret_cast<_Unwind_Exception*>(header->landing);
}
void DeleteForeignHeader(Header* header) { header->~Header(); std::free(header); }

bool RethrowThroughHost(_Unwind_Exception* exception, void* returnAddress) {
#if defined(__linux__)
    if (!Gnu(exception->exception_class)) return false;
    using Rethrow = _Unwind_Reason_Code (*)(_Unwind_Exception*);
    const auto rethrow = reinterpret_cast<Rethrow>(LibcUnwind::HostUnwinder(returnAddress, "_Unwind_Resume_or_Rethrow", reinterpret_cast<void*>(&_Unwind_Resume_or_Rethrow_nid_postfix)));
    if (!rethrow) return false;
    rethrow(exception);
    return true;
#else
    return false;
#endif
}

void Release(void* object) {
    if (!object) return;
    auto* header = FromObject(object);
    auto* allocation = AllocationOf(header);
    if (allocation->references.fetch_sub(1, std::memory_order_acq_rel) == 1) {
        try {
            if (header->destructor) {
#ifdef _WIN32
                if (!header->_pad) {
                    using GuestDestructor = void (__attribute__((sysv_abi)) *)(void*);
                    reinterpret_cast<GuestDestructor>(header->destructor)(object);
                } else
#endif
                header->destructor(object);
            }
        }
        catch (...) { Terminate(); }
        allocation->~Allocation();
        std::free(allocation);
    }
}

static void APS5_VABI Cleanup(_Unwind_Reason_Code reason, _Unwind_Exception* exception) {
    if (reason != _URC_FOREIGN_EXCEPTION_CAUGHT) Terminate();
    auto* header = FromUnwind(exception);
#ifdef __APPLE__
    for (auto* caught = globals.caught; caught; caught = caught->next) {
        if (!caught->hostCatch || Primary(caught) != header) continue;
        header = caught;
        break;
    }
    if (header->hostCatch) {
        header->hostCatch = 0;
        if (--header->handlers != 0) return;
        auto** caught = &globals.caught;
        while (*caught && *caught != header) caught = &(*caught)->next;
        if (*caught) *caught = header->next;
        header->next = nullptr;
    }
#endif
    if (header->unwind.exception_class == DependentClass) {
        Release(reinterpret_cast<void*>(header->type));
        header->~Header();
        std::free(header);
    } else Release(header + 1);
}

#ifdef __APPLE__
extern "C" void** HostExceptionGlobals() asm("___cxa_get_globals");

_Unwind_Exception* RecordHostCatch(Header* header) {
    __cxa_begin_catch_nid_postfix(&header->unwind);
    header->hostCatch = 1;
    auto* primary = Primary(header);
    if (!primary->unwind.exception_cleanup) primary->unwind.exception_cleanup = Cleanup;
    return &primary->unwind;
}

bool HostHoldsGuestException() {
    return *HostExceptionGlobals() != nullptr && abi::__cxa_current_exception_type() == nullptr &&
        globals.caught && globals.caught->hostCatch;
}

[[noreturn]] void RethrowHostCatch() {
    auto* header = globals.caught;
    if (HostHoldsGuestException()) *HostExceptionGlobals() = nullptr;
    globals.caught = header->next;
    header->next = nullptr;
    header->hostCatch = 0;
    header->handlers = 0;
    ++globals.uncaught;
    _Unwind_RaiseException_nid_postfix(&header->unwind);
    __cxa_begin_catch_nid_postfix(&header->unwind);
    InvokeTerminate(header->terminate ? header->terminate : terminateHandler.load());
}
#endif

bool Equal(const std::type_info* a, const std::type_info* b) {
    return a == b || (a && b && std::strcmp(a->name(), b->name()) == 0);
}

static const std::type_info* TypeOfTypeInfo(const std::type_info* type) {
    auto table = *reinterpret_cast<const std::type_info* const* const*>(type);
    return table[-1];
}

static const std::type_info* BaseAtSameAddress(const std::type_info* type) {
    const char* kind = TypeOfTypeInfo(type)->name();
    if (std::strcmp(kind, "N10__cxxabiv120__si_class_type_infoE") == 0)
        return static_cast<const __cxxabiv1::__si_class_type_info*>(type)->__base_type;
    if (std::strcmp(kind, "N10__cxxabiv121__vmi_class_type_infoE") != 0) return nullptr;
    auto* vmi = static_cast<const __cxxabiv1::__vmi_class_type_info*>(type);
    if (vmi->__base_count != 1 || (vmi->__base_info[0].__offset_flags & ~2L) != 0) return nullptr;
    return vmi->__base_info[0].__base_type;
}

const char* Kind(const std::type_info* type) {
    const std::type_info* kind = TypeOfTypeInfo(type);
    for (unsigned depth = 0; depth < 16 && std::strncmp(kind->name(), "N10__cxxabiv1", 13) != 0; ++depth) {
        const std::type_info* base = BaseAtSameAddress(kind);
        if (!base) break;
        kind = base;
    }
    return kind->name();
}

struct Search {
    const std::type_info* wanted;
    void* found {};
    unsigned count {};
};

struct BaseLocation {
    void* object;
    std::uintptr_t identity;
};

template<class Visitor>
void VisitBases(const std::type_info* type, BaseLocation location, bool publicPath, Visitor& visitor, unsigned depth = 0) {
    if (!type) return;
    if (depth > 128) Terminate();
    visitor(type, location, publicPath);
    const char* kind = Kind(type);
    if (std::strcmp(kind, "N10__cxxabiv120__si_class_type_infoE") == 0) {
        auto* si = static_cast<const __cxxabiv1::__si_class_type_info*>(type);
        VisitBases(si->__base_type, location, publicPath, visitor, depth + 1);
    } else if (std::strcmp(kind, "N10__cxxabiv121__vmi_class_type_infoE") == 0) {
        auto* vmi = static_cast<const __cxxabiv1::__vmi_class_type_info*>(type);
        for (unsigned i = 0; i < vmi->__base_count; ++i) {
            const auto& base = vmi->__base_info[i];
            auto offset = base.__offset_flags >> 8;
            BaseLocation next = location;
            if (base.__offset_flags & 1) {
                if (location.object) {
                    auto* vtable = *static_cast<const unsigned char* const*>(location.object);
                    std::memcpy(&offset, vtable + offset, sizeof(offset));
                } else {
                    next.identity = reinterpret_cast<std::uintptr_t>(base.__base_type);
                    offset = 0;
                }
            }
            if (location.object) next.object = static_cast<unsigned char*>(location.object) + offset;
            else next.identity += offset;
            VisitBases(base.__base_type, next, publicPath && (base.__offset_flags & 2), visitor, depth + 1);
        }
    }
}

void Bases(const std::type_info* type, void* object, Search& search) {
    std::uintptr_t identity = 0;
    bool reachedPublicly = false;
    auto visitor = [&](const std::type_info* candidate, BaseLocation location, bool publicPath) {
        if (!Equal(candidate, search.wanted)) return;
        if (!search.count) { search.found = location.object; identity = location.identity; search.count = 1; reachedPublicly = publicPath; }
        else if (search.found != location.object || identity != location.identity) search.count = 2;
        else if (publicPath) reachedPublicly = true;
    };
    VisitBases(type, {object, 0}, true, visitor);
    if (search.count == 1 && !reachedPublicly) search.count = 0;
}

bool APS5_VABI UpcastTypeInfo(const std::type_info* self, const __cxxabiv1::__class_type_info* destination,
                              void** object) {
    if (!self || !destination || !object) throw std::invalid_argument("invalid RTTI upcast arguments");
    Search search {destination};
    Bases(self, *object, search);
    if (search.count != 1) return false;
    *object = search.found;
    return true;
}

struct CallbackLocation {
    void* object;
    std::uintptr_t identity;
    __cxxabiv1::__class_type_info::__sub_kind path;
    const std::type_info* virtualBase;
};

template<class Visitor>
void VisitCallbackBases(const std::type_info* type, CallbackLocation location, Visitor& visitor, unsigned depth = 0) {
    using ClassTypeInfo = __cxxabiv1::__class_type_info;
    if (!type) return;
    if (depth > 128) Terminate();
    visitor(type, location);
    const char* kind = Kind(type);
    if (std::strcmp(kind, "N10__cxxabiv120__si_class_type_infoE") == 0) {
        const auto* si = static_cast<const __cxxabiv1::__si_class_type_info*>(type);
        VisitCallbackBases(si->__base_type, location, visitor, depth + 1);
        return;
    }
    if (std::strcmp(kind, "N10__cxxabiv121__vmi_class_type_infoE") != 0) return;
    const auto* vmi = static_cast<const __cxxabiv1::__vmi_class_type_info*>(type);
    for (unsigned index = 0; index < vmi->__base_count; ++index) {
        const auto& base = vmi->__base_info[index];
        const bool isVirtual = (base.__offset_flags & 1) != 0;
        const bool isPublic = (base.__offset_flags & 2) != 0;
        auto offset = base.__offset_flags >> 8;
        CallbackLocation next = location;
        if (isVirtual) {
            next.path = static_cast<ClassTypeInfo::__sub_kind>(next.path | ClassTypeInfo::__contained_virtual_mask);
            next.virtualBase = base.__base_type;
            if (location.object) {
                const auto* addressPoint = *static_cast<const std::intptr_t* const*>(location.object);
                std::memcpy(&offset, reinterpret_cast<const unsigned char*>(addressPoint) + offset, sizeof(offset));
            } else {
                next.identity = reinterpret_cast<std::uintptr_t>(base.__base_type);
                offset = 0;
            }
        }
        if (!isPublic)
            next.path = static_cast<ClassTypeInfo::__sub_kind>(next.path & ~ClassTypeInfo::__contained_public_mask);
        if (location.object) {
            next.object = static_cast<unsigned char*>(location.object) + offset;
            next.identity = reinterpret_cast<std::uintptr_t>(next.object);
        } else next.identity += offset;
        VisitCallbackBases(base.__base_type, next, visitor, depth + 1);
    }
}

bool APS5_VABI UpcastTypeInfoResult(const __cxxabiv1::__class_type_info* self,
                                   const __cxxabiv1::__class_type_info* destination, const void* object,
                                   __cxxabiv1::__class_type_info::__upcast_result& result) {
    using ClassTypeInfo = __cxxabiv1::__class_type_info;
    if (!self || !destination) throw std::invalid_argument("invalid RTTI upcast result arguments");
    const auto sentinel = reinterpret_cast<const ClassTypeInfo*>(std::uintptr_t{1});
    bool found = false;
    bool ambiguous = false;
    std::uintptr_t identity = 0;
    auto visitor = [&](const std::type_info* candidate, CallbackLocation location) {
        if (ambiguous) return;
        if (!Equal(candidate, destination)) return;
        const auto* candidateBase = location.virtualBase
                                        ? static_cast<const ClassTypeInfo*>(location.virtualBase)
                                        : sentinel;
        if (!found) {
            found = true;
            identity = location.identity;
            result.dst_ptr = location.object;
            result.part2dst = location.path;
            result.base_type = candidateBase;
            return;
        }
        if (identity != location.identity) {
            result.dst_ptr = nullptr;
            result.part2dst = ClassTypeInfo::__contained_ambig;
            result.base_type = nullptr;
            ambiguous = true;
            return;
        }
        result.part2dst = static_cast<ClassTypeInfo::__sub_kind>(result.part2dst | location.path);
        if (result.base_type != candidateBase) result.base_type = sentinel;
    };
    VisitCallbackBases(self, {const_cast<void*>(object), reinterpret_cast<std::uintptr_t>(object), ClassTypeInfo::__contained_public, nullptr}, visitor);
    return found;
}

bool APS5_VABI DynamicCastTypeInfo(const __cxxabiv1::__class_type_info* self, std::ptrdiff_t sourceToDestination,
                                   __cxxabiv1::__class_type_info::__sub_kind accessPath,
                                   const __cxxabiv1::__class_type_info* destination, const void* object,
                                   const __cxxabiv1::__class_type_info* source, const void* sourceObject,
                                   __cxxabiv1::__class_type_info::__dyncast_result& result) {
    using ClassTypeInfo = __cxxabiv1::__class_type_info;
    if (!self || !destination || !source) throw std::invalid_argument("invalid RTTI dynamic cast arguments");
    const auto rootPath = accessPath;
    bool sourcePresent = false;
    bool sourcePublic = false;
    struct Candidate {
        const void* object;
        std::uintptr_t identity;
        ClassTypeInfo::__sub_kind path;
        ClassTypeInfo::__sub_kind toSource;
        bool containsSource;
    };
    std::vector<Candidate> candidates;
    auto visitor = [&](const std::type_info* candidate, CallbackLocation location) {
        if (Equal(candidate, source) && location.object == sourceObject) {
            sourcePresent = true;
            if (location.path & ClassTypeInfo::__contained_public_mask) sourcePublic = true;
            result.whole2src = static_cast<ClassTypeInfo::__sub_kind>(result.whole2src | location.path);
        }
        if (!Equal(candidate, destination)) return;
        bool containsSource = false;
        ClassTypeInfo::__sub_kind toSource = ClassTypeInfo::__not_contained;
        auto sourceVisitor = [&](const std::type_info* base, CallbackLocation baseLocation) {
            if (!Equal(base, source) || baseLocation.object != sourceObject) return;
            toSource = containsSource ? static_cast<ClassTypeInfo::__sub_kind>(toSource | baseLocation.path) : baseLocation.path;
            containsSource = true;
        };
        VisitCallbackBases(candidate, {location.object, location.identity, ClassTypeInfo::__contained_public, nullptr}, sourceVisitor);
        auto found = std::find_if(candidates.begin(), candidates.end(), [&](const Candidate& entry) {
            return entry.identity == location.identity;
        });
        if (found == candidates.end())
            candidates.push_back({location.object, location.identity, location.path, toSource, containsSource});
        else {
            found->path = static_cast<ClassTypeInfo::__sub_kind>(found->path | location.path);
            found->toSource = static_cast<ClassTypeInfo::__sub_kind>(found->toSource | toSource);
            found->containsSource = found->containsSource || containsSource;
        }
    };
    result.whole2src = ClassTypeInfo::__unknown;
    if (result.whole_details & 0x10) {
        if (std::strcmp(Kind(self), "N10__cxxabiv121__vmi_class_type_infoE") == 0)
            result.whole_details = static_cast<const __cxxabiv1::__vmi_class_type_info*>(self)->__flags;
        else result.whole_details = 0;
    }
    VisitCallbackBases(self, {const_cast<void*>(object), reinterpret_cast<std::uintptr_t>(object), rootPath, nullptr}, visitor);
    result.dst_ptr = nullptr;
    result.whole2dst = ClassTypeInfo::__unknown;
    result.dst2src = ClassTypeInfo::__unknown;
    std::vector<Candidate*> downcasts;
    std::vector<Candidate*> publicTargets;
    for (auto& candidate : candidates) {
        if (candidate.path & ClassTypeInfo::__contained_public_mask) publicTargets.push_back(&candidate);
        if (candidate.containsSource && (candidate.toSource & ClassTypeInfo::__contained_public_mask))
            downcasts.push_back(&candidate);
    }
    if (downcasts.size() == 1) {
        result.dst_ptr = downcasts.front()->object;
        result.whole2dst = downcasts.front()->path;
        result.dst2src = downcasts.front()->toSource;
        return false;
    }
    if (downcasts.size() > 1) {
        result.dst2src = ClassTypeInfo::__contained_ambig;
        return true;
    }
    if (candidates.size() > 1) {
        result.whole2dst = ClassTypeInfo::__contained_ambig;
        return true;
    }
    if (publicTargets.size() == 1 && sourcePresent && sourcePublic) {
        result.dst_ptr = publicTargets.front()->object;
        result.whole2dst = publicTargets.front()->path;
        result.dst2src = ClassTypeInfo::__not_contained;
        return false;
    }
    if (publicTargets.size() > 1) {
        result.dst2src = ClassTypeInfo::__contained_ambig;
        return true;
    }
    if (sourceToDestination == -2) result.dst2src = ClassTypeInfo::__not_contained;
    return false;
}

bool PointerMatch(const __cxxabiv1::__pbase_type_info* caught, const __cxxabiv1::__pbase_type_info* thrown,
                  void*& object, unsigned depth, bool constPath) {
    if (depth > 64) return false;
    unsigned added = (caught->__flags & 7) & ~(thrown->__flags & 7);
    if (((thrown->__flags & 7) & ~(caught->__flags & 7)) || (depth && added && !constPath)) return false;
    if ((caught->__flags & 0x60) & ~(thrown->__flags & 0x60)) return false;
    if (Equal(caught->__pointee, thrown->__pointee)) return true;
    if (std::strcmp(Kind(caught->__pointee), "N10__cxxabiv119__pointer_type_infoE") == 0 &&
        std::strcmp(Kind(thrown->__pointee), "N10__cxxabiv119__pointer_type_infoE") == 0)
        return PointerMatch(static_cast<const __cxxabiv1::__pbase_type_info*>(caught->__pointee),
                            static_cast<const __cxxabiv1::__pbase_type_info*>(thrown->__pointee), object,
                            depth + 1, constPath && (caught->__flags & 1));
    if (depth) return false;
    if (std::strcmp(caught->__pointee->name(), "v") == 0 &&
        std::strcmp(Kind(thrown->__pointee), "N10__cxxabiv120__function_type_infoE") != 0) return true;
    Search search {caught->__pointee};
    Bases(thrown->__pointee, object, search);
    if (search.count != 1) return false;
    object = search.found;
    return true;
}

static bool MemberPointerMatch(const __cxxabiv1::__pointer_to_member_type_info* caught, const std::type_info* thrown,
                               void*& object) {
    if (std::strcmp(thrown->name(), "Dn") == 0) {
        static const std::ptrdiff_t nullData = -1;
        static const std::ptrdiff_t nullFunction[2] {};
        const bool function = std::strcmp(Kind(caught->__pointee), "N10__cxxabiv120__function_type_infoE") == 0;
        object = const_cast<std::ptrdiff_t*>(function ? nullFunction : &nullData);
        return true;
    }
    if (std::strcmp(Kind(thrown), "N10__cxxabiv129__pointer_to_member_type_infoE") != 0) return false;
    auto* t = static_cast<const __cxxabiv1::__pointer_to_member_type_info*>(thrown);
    return Equal(caught->__context, t->__context) && Equal(caught->__pointee, t->__pointee) && PointerMatch(caught, t, object, 0, true);
}

bool Match(const std::type_info* caught, const std::type_info* thrown, void*& object) {
    if (!caught || Equal(caught, thrown)) return true;
    if (!thrown) return false;
    const char* caughtKind = Kind(caught);
    const char* thrownKind = Kind(thrown);
    if (std::strcmp(caughtKind, "N10__cxxabiv119__pointer_type_infoE") == 0 &&
        std::strcmp(thrownKind, "N10__cxxabiv119__pointer_type_infoE") == 0) {
        return PointerMatch(static_cast<const __cxxabiv1::__pointer_type_info*>(caught),
                            static_cast<const __cxxabiv1::__pointer_type_info*>(thrown), object, 0, true);
    }
    if (std::strcmp(caughtKind, "N10__cxxabiv119__pointer_type_infoE") == 0 && std::strcmp(thrown->name(), "Dn") == 0) {
        object = nullptr;
        return true;
    }
    if (std::strcmp(caughtKind, "N10__cxxabiv129__pointer_to_member_type_infoE") == 0)
        return MemberPointerMatch(static_cast<const __cxxabiv1::__pointer_to_member_type_info*>(caught), thrown, object);
    Search search {caught};
    Bases(thrown, object, search);
    if (search.count == 1) { object = search.found; return true; }
    return false;
}
}

extern "C" {
void* APS5_VABI __cxa_allocate_exception_nid_postfix(std::size_t size) {
    using namespace LibcException;
    if (size > std::numeric_limits<std::size_t>::max() - sizeof(Allocation)) Terminate();
    void* storage = std::malloc(sizeof(Allocation) + size);
    if (!storage) Terminate();
    static_assert(offsetof(Allocation, header) + sizeof(Header) == sizeof(Allocation));
    auto* allocation = new (storage) Allocation;
    return &allocation->header + 1;
}
void APS5_VABI __cxa_free_exception_nid_no_patch(void* object) {
    if (!object) return;
    auto* allocation = LibcException::AllocationOf(LibcException::FromObject(object));
    allocation->~Allocation();
    std::free(allocation);
}

void APS5_VABI __cxa_free_exception_nid_postfix(void* a0) {
    __cxa_free_exception_nid_no_patch(a0);
}

[[noreturn]] static void ThrowFromSite(void* object, std::type_info* type, void (*destructor)(void*), void* throwSite) {
    using namespace LibcException;
    auto* header = FromObject(object);
    header->type = type;
    header->destructor = destructor;
    header->terminate = terminateHandler.load(std::memory_order_acquire);
    header->adjusted = object;
    header->unwind.exception_class = PrimaryClass;
    header->unwind.exception_cleanup = Cleanup;
    ++globals.uncaught;
    _Unwind_RaiseException_nid_postfix(&header->unwind);

    RawLog("[libc] unhandled exception '%s' thrown from %p\n", type ? type->name() : "?", throwSite);
    __cxa_begin_catch_nid_postfix(&header->unwind);

    InvokeTerminate(header->terminate);
}

[[noreturn]] void APS5_VABI __cxa_throw_nid_postfix(void* object, std::type_info* type, void (*destructor)(void*)) {
    ThrowFromSite(object, type, destructor, __builtin_return_address(0));
}

LibcException::Header* APS5_VABI __cxa_init_primary_exception_nid_postfix(void* object, std::type_info* type, void (*destructor)(void*)) {
    using namespace LibcException;
    auto* header = FromObject(object);
    AllocationOf(header)->references.store(0, std::memory_order_relaxed);
    header->type = type;
    header->destructor = destructor;
    header->terminate = terminateHandler.load(std::memory_order_acquire);
    header->adjusted = object;
    header->unwind.exception_class = PrimaryClass;
    header->unwind.exception_cleanup = Cleanup;
    return header;
}

void* APS5_VABI __cxa_begin_catch_nid_no_patch(void* exception) {
    using namespace LibcException;
    auto* unwind = static_cast<_Unwind_Exception*>(exception);
    if (!unwind) Terminate();
    Header* header;
    if (Native(unwind->exception_class)) {
        header = FromUnwind(unwind);
        if (globals.uncaught) --globals.uncaught;
    } else if (globals.caught && UnwindOf(globals.caught) == unwind) {
        header = globals.caught;
    } else {
        void* storage = std::malloc(sizeof(Header));
        if (!storage) Terminate();
        header = new (storage) Header;
        header->unwind.exception_class = unwind->exception_class;
        header->landing = reinterpret_cast<std::uintptr_t>(unwind);
    }
    if (!Native(unwind->exception_class)) header->adjusted = ForeignObject(unwind);
    header->handlers = header->handlers < 0 ? -header->handlers + 1 : header->handlers + 1;
    if (globals.caught != header) { header->next = globals.caught; globals.caught = header; }
    return header->adjusted;
}

void* APS5_VABI __cxa_begin_catch_nid_postfix(void* a0) {
    return __cxa_begin_catch_nid_no_patch(a0);
}

void APS5_VABI __cxa_end_catch_nid_no_patch() {
    using namespace LibcException;
    auto* header = globals.caught;
    if (!header) return;
    if (header->handlers < 0) {
        if (++header->handlers == 0) {
            globals.caught = header->next;
            if (!Native(header->unwind.exception_class)) DeleteForeignHeader(header);
        }
    } else if (--header->handlers == 0) {
        globals.caught = header->next;
        bool foreign = !Native(header->unwind.exception_class);
        _Unwind_DeleteException_nid_postfix(UnwindOf(header));

        if (foreign) DeleteForeignHeader(header);
    }
}

void APS5_VABI __cxa_end_catch_nid_postfix() {
    __cxa_end_catch_nid_no_patch();
}

[[noreturn]] void APS5_VABI __cxa_rethrow_nid_no_patch() {
    using namespace LibcException;
    auto* header = globals.caught;
#ifdef __APPLE__
    if (!header && abi::__cxa_current_exception_type()) abi::__cxa_rethrow();
#endif
    if (!header) Terminate();
#ifdef __APPLE__
    if (header->hostCatch) RethrowHostCatch();
#endif
    header->handlers = -header->handlers;
    if (Native(header->unwind.exception_class)) ++globals.uncaught;
    if (!RethrowThroughHost(UnwindOf(header), __builtin_return_address(0))) _Unwind_RaiseException_nid_postfix(UnwindOf(header));
    __cxa_begin_catch_nid_postfix(UnwindOf(header));

    InvokeTerminate(header->terminate ? header->terminate : terminateHandler.load());
}

[[noreturn]] void APS5_VABI __cxa_rethrow_nid_postfix() {
    __cxa_rethrow_nid_no_patch();
}

void* APS5_VABI __cxa_get_exception_ptr_nid_postfix(void* exception) {
    auto* unwind = static_cast<_Unwind_Exception*>(exception);
    return LibcException::Native(unwind->exception_class) ? LibcException::FromUnwind(unwind)->adjusted : LibcException::ForeignObject(unwind);
}
std::type_info* APS5_VABI __cxa_current_exception_type_nid_postfix() {
    using namespace LibcException;
    return globals.caught && Native(globals.caught->unwind.exception_class) ? Primary(globals.caught)->type : nullptr;
}
void* APS5_VABI __cxa_get_globals_nid_postfix() { return &LibcException::globals; }
void* APS5_VABI __cxa_get_globals_fast_nid_postfix() { return &LibcException::globals; }
bool APS5_VABI __cxa_uncaught_exception_nid_postfix() { return __cxa_uncaught_exceptions_nid_postfix() != 0; }
unsigned APS5_VABI __cxa_uncaught_exceptions_nid_postfix() {
    using namespace LibcException;
#ifdef __APPLE__
    if (globals.caught && globals.caught->hostCatch && *HostExceptionGlobals() == nullptr) return globals.uncaught + 1;
#endif
    return globals.uncaught;
}
bool APS5_VABI _ZSt18uncaught_exceptionv_nid_no_patch() { return __cxa_uncaught_exception_nid_postfix(); }

bool APS5_VABI _ZSt18uncaught_exceptionv_nid_postfix() {
    return _ZSt18uncaught_exceptionv_nid_no_patch();
}
int APS5_VABI _ZSt19uncaught_exceptionsv_nid_postfix() { return static_cast<int>(__cxa_uncaught_exceptions_nid_postfix()); }
[[noreturn]] void APS5_VABI _ZSt9terminatev_nid_postfix() { LibcException::Terminate(); }

LibcTerminateHandler APS5_VABI _ZSt13set_terminatePFvvE_nid_postfix(LibcTerminateHandler handler) {
    return LibcException::terminateHandler.exchange(handler ? handler : std::abort);
}
LibcTerminateHandler APS5_VABI _ZSt13get_terminatev_nid_postfix() { return LibcException::terminateHandler.load(); }

void APS5_VABI __cxa_increment_exception_refcount_nid_no_patch(void* object) {
    if (object) LibcException::AllocationOf(LibcException::FromObject(object))->references.fetch_add(1, std::memory_order_relaxed);
}

void APS5_VABI __cxa_increment_exception_refcount_nid_postfix(void* object) {
    __cxa_increment_exception_refcount_nid_no_patch(object);
}
void APS5_VABI __cxa_decrement_exception_refcount_nid_no_patch(void* object) { LibcException::Release(object); }

void APS5_VABI __cxa_decrement_exception_refcount_nid_postfix(void* object) {
    __cxa_decrement_exception_refcount_nid_no_patch(object);
}
void* APS5_VABI __cxa_current_primary_exception_nid_postfix() {
    using namespace LibcException;
    if (!globals.caught || !Native(globals.caught->unwind.exception_class)) return nullptr;
    void* object = Primary(globals.caught) + 1;
    __cxa_increment_exception_refcount_nid_postfix(object);

    return object;
}
void* APS5_VABI __cxa_allocate_dependent_exception_nid_postfix() {
    void* storage = std::malloc(sizeof(LibcException::Header));
    if (!storage) LibcException::Terminate();
    return new (storage) LibcException::Header;
}
void APS5_VABI __cxa_free_dependent_exception_nid_postfix(void* storage) {
    if (!storage) return;
    static_cast<LibcException::Header*>(storage)->~Header();
    std::free(storage);
}
void APS5_VABI __cxa_rethrow_primary_exception_nid_no_patch(void* object) {
    using namespace LibcException;
    if (!object) return;
    auto* header = static_cast<Header*>(__cxa_allocate_dependent_exception_nid_postfix());
    header->type = reinterpret_cast<std::type_info*>(object);
    header->adjusted = object;
    header->terminate = terminateHandler.load();
    header->unwind.exception_class = DependentClass;
    header->unwind.exception_cleanup = Cleanup;
    __cxa_increment_exception_refcount_nid_postfix(object);

    ++globals.uncaught;
    _Unwind_RaiseException_nid_postfix(&header->unwind);
    __cxa_begin_catch_nid_postfix(&header->unwind);

    InvokeTerminate(header->terminate);
}

void APS5_VABI __cxa_rethrow_primary_exception_nid_postfix(void* object) {
    __cxa_rethrow_primary_exception_nid_no_patch(object);
}

void* APS5_VABI __dynamic_cast_nid_no_patch(const void* source, const __cxxabiv1::__class_type_info* sourceType,
                                         const __cxxabiv1::__class_type_info* destinationType, std::ptrdiff_t) {
    using namespace LibcException;
    if (!source) return nullptr;
    auto* vtable = *static_cast<const std::uintptr_t* const*>(source);
    auto* complete = const_cast<unsigned char*>(static_cast<const unsigned char*>(source)) + static_cast<std::intptr_t>(vtable[-2]);
    auto* dynamicType = reinterpret_cast<const std::type_info*>(vtable[-1]);
    Search downcastTarget {destinationType};
    auto visitor = [&](const std::type_info* candidate, BaseLocation location, bool) {
        if (!Equal(candidate, destinationType)) return;
        bool containsSource = false;
        auto sourceVisitor = [&](const std::type_info* base, BaseLocation baseLocation, bool publicPath) {
            if (publicPath && Equal(base, sourceType) && baseLocation.object == source) containsSource = true;
        };
        VisitBases(candidate, location, true, sourceVisitor);
        if (!containsSource) return;
        if (!downcastTarget.count) { downcastTarget.found = location.object; downcastTarget.count = 1; }
        else if (downcastTarget.found != location.object) downcastTarget.count = 2;
    };
    VisitBases(dynamicType, {complete, 0}, true, visitor);
    if (downcastTarget.count == 1) return downcastTarget.found;
    bool sourceIsPublic = false;
    auto sourceVisitor = [&](const std::type_info* candidate, BaseLocation location, bool publicPath) {
        if (publicPath && Equal(candidate, sourceType) && location.object == source) sourceIsPublic = true;
    };
    VisitBases(dynamicType, {complete, 0}, true, sourceVisitor);
    if (!sourceIsPublic) return nullptr;
    Search publicTarget {destinationType};
    Bases(dynamicType, complete, publicTarget);
    return publicTarget.count == 1 ? publicTarget.found : nullptr;
}

void* APS5_VABI __dynamic_cast_nid_postfix(const void* source, const __cxxabiv1::__class_type_info* sourceType, const __cxxabiv1::__class_type_info* destinationType, std::ptrdiff_t a3) {
    return __dynamic_cast_nid_no_patch(source, sourceType, destinationType, a3);
}

[[noreturn]] void APS5_VABI __cxa_call_terminate_nid_postfix(void* exception) {
    __cxa_begin_catch_nid_postfix(exception);

    LibcException::Terminate();
}
[[noreturn]] void APS5_VABI __cxa_pure_virtual_nid_no_patch() { LibcException::Terminate(); }

[[noreturn]] void APS5_VABI __cxa_pure_virtual_nid_postfix() {
    __cxa_pure_virtual_nid_no_patch();
}
[[noreturn]] void APS5_VABI __cxa_deleted_virtual_nid_postfix() { LibcException::Terminate(); }
}
