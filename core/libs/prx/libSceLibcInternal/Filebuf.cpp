#include "prx/libSceLibcInternal/include/InventoryExports.hpp"
#include "prx/libSceLibcInternal/include/InventoryExports6.hpp"
#include "prx/libSceLibcInternal/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#elif defined(__APPLE__)
#include <mach/mach.h>
#include <mach/mach_vm.h>
#elif defined(__linux__)
#include "prx/libc/include/specifics/linux/HostMapping.hpp"
#endif

extern "C" {
extern std::int32_t _ZNSt6locale2id7_Id_cntE_nid_postfix;
extern std::uint64_t _ZNSt7codecvtIcc9_MbstatetE2idE_nid_postfix;
extern GuestLocale::Implementation* _ZSt21_sceLibcClassicLocale_nid_postfix;
}

namespace {

struct ErrnoGuard {
    int savedErrno = errno;
    ~ErrnoGuard() noexcept { errno = savedErrno; }
};

bool ValidSpan(const void* pointer, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!pointer) return false;
    const auto address = reinterpret_cast<std::uintptr_t>(pointer);
    return bytes - 1 <= std::numeric_limits<std::uintptr_t>::max() - address;
}

template<typename T>
bool CopyInAtOffset(const void* base, std::size_t offset, T& dest) {
    if (!base) return false;
    const auto address = reinterpret_cast<std::uintptr_t>(base);
    if (offset > std::numeric_limits<std::uintptr_t>::max() - address) return false;
    const void* src = reinterpret_cast<const void*>(address + offset);
    if (!ValidSpan(src, sizeof(T))) return false;
    const ErrnoGuard savedErrno;
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(src, sizeof(T));
    return GuestReadable_nid_no_patch(src, sizeof(T)) &&
        GuestCopyIn_nid_no_patch(&dest, src, sizeof(T));
}

bool IsExecutableAddress(const void* address) {
    if (!address) return false;
    const ErrnoGuard savedErrno;
#ifdef _WIN32
    MEMORY_BASIC_INFORMATION info{};
    if (VirtualQuery(address, &info, sizeof(info)) != sizeof(info)) return false;
    if (info.State != MEM_COMMIT) return false;
    if ((info.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0) return false;
    const DWORD protect = info.Protect & 0xffU;
    return protect == PAGE_EXECUTE || protect == PAGE_EXECUTE_READ ||
        protect == PAGE_EXECUTE_READWRITE || protect == PAGE_EXECUTE_WRITECOPY;
#elif defined(__APPLE__)
    const mach_vm_address_t target = reinterpret_cast<mach_vm_address_t>(address);
    mach_vm_address_t region = target;
    mach_vm_size_t size = 0;
    vm_region_basic_info_data_64_t info{};
    mach_msg_type_number_t count = VM_REGION_BASIC_INFO_COUNT_64;
    mach_port_t object = MACH_PORT_NULL;
    if (mach_vm_region(mach_task_self(), &region, &size, VM_REGION_BASIC_INFO_64,
            reinterpret_cast<vm_region_info_t>(&info), &count, &object) != KERN_SUCCESS)
        return false;
    if (object != MACH_PORT_NULL) mach_port_deallocate(mach_task_self(), object);
    return target >= region && (target - region) < size && (info.protection & VM_PROT_EXECUTE) != 0;
#elif defined(__linux__)
    const auto mapping = HostMapping::Find(
        static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(address)),
        "basic_filebuf::IsExecutableAddress");
    return mapping && mapping->executable;
#else
    return false;
#endif
}

FileStream* FilebufStream_nid_no_patch(void* self) {
    constexpr std::size_t FileOffset = 0xa8;
    FileStream* stream = nullptr;
    if (!CopyInAtOffset(self, FileOffset, stream))
        GuestFault_nid_no_patch(__func__);
    return stream;
}

template<typename TElement>
struct FilebufLayout {
    const void* vtable;
    char* getFirst;
    char* putFirst;
    char** getFirstSlot;
    char** putFirstSlot;
    char* getNext;
    char* putNext;
    char** getNextSlot;
    char** putNextSlot;
    char* getEnd;
    char* putEnd;
    char** getEndSlot;
    char** putEndSlot;
    const void* locale;
    char* savedGetFirst;
    char* savedGetEnd;
    const GuestLocale::Facet* codecvt;
    TElement putback;
    unsigned char wroteSome;
    std::uint64_t state[2];
    unsigned char closeFile;
    FileStream* file;
};

using NarrowFilebuf = FilebufLayout<char>;
using WideFilebuf = FilebufLayout<std::uint16_t>;

static_assert(offsetof(NarrowFilebuf, getFirst) == 0x08);
static_assert(offsetof(NarrowFilebuf, getFirstSlot) == 0x18);
static_assert(offsetof(NarrowFilebuf, getNextSlot) == 0x38);
static_assert(offsetof(NarrowFilebuf, getEndSlot) == 0x58);
static_assert(offsetof(NarrowFilebuf, locale) == 0x68);
static_assert(offsetof(NarrowFilebuf, codecvt) == 0x80);
static_assert(offsetof(NarrowFilebuf, wroteSome) == 0x89);
static_assert(offsetof(NarrowFilebuf, state) == 0x90);
static_assert(offsetof(NarrowFilebuf, file) == 0xa8);
static_assert(offsetof(WideFilebuf, getNextSlot) == offsetof(NarrowFilebuf, getNextSlot));
static_assert(offsetof(WideFilebuf, codecvt) == offsetof(NarrowFilebuf, codecvt));
static_assert(offsetof(WideFilebuf, putback) == 0x88);
static_assert(offsetof(WideFilebuf, wroteSome) == 0x8a);
static_assert(offsetof(WideFilebuf, state) == 0x90);
static_assert(offsetof(WideFilebuf, closeFile) == 0xa0);
static_assert(offsetof(WideFilebuf, file) == 0xa8);
static_assert(offsetof(GuestLocale::FacetVtable, deleteObject) == 0x08);
static_assert(offsetof(GuestLocale::FacetVtable, release) == 0x18);
static_assert(offsetof(GuestLocale::Implementation, facets) == 0x10);
static_assert(offsetof(GuestLocale::Implementation, facetCount) == 0x18);
static_assert(offsetof(GuestLocale::Implementation, transparent) == 0x24);
static_assert(offsetof(GuestLocale::Implementation, name) == 0x28);
static_assert(offsetof(GuestLocale::FacetVtable, retain) == 0x10);
static_assert(offsetof(GuestLocale::CodecvtVtable, alwaysNoconv) == 0x20);
static_assert(offsetof(GuestLocale::CodecvtVtable, unshift) == 0x48);

constexpr std::size_t FilebufPbackfailSlot = 0x28;
constexpr std::size_t FilebufUflowSlot = 0x40;
constexpr std::size_t UnshiftGrowth = 8;
constexpr int StreamEof = -1;
constexpr int CodecvtOk = 0;
constexpr int CodecvtPartial = 1;
constexpr int CodecvtNoconv = 3;

template<typename T>
T ReadField(const void* base, std::size_t offset, const char* function) {
    T value{};
    if (!CopyInAtOffset(base, offset, value))
        GuestFault_nid_no_patch(function);
    return value;
}

void* WritableField(void* base, std::size_t offset, std::size_t bytes, const char* function) {
    const auto address = reinterpret_cast<std::uintptr_t>(base);
    if (!base || offset > std::numeric_limits<std::uintptr_t>::max() - address)
        GuestFault_nid_no_patch(function);
    void* destination = reinterpret_cast<void*>(address + offset);
    if (!ValidSpan(destination, bytes))
        GuestFault_nid_no_patch(function);
    const ErrnoGuard savedErrno;
    bool writable = false;
    {
        const GuestArena::HostWrite guard(destination, bytes);
        writable = guard.Open() && GuestWritable_nid_no_patch(destination, bytes);
    }
    if (!writable)
        GuestFault_nid_no_patch(function);
    return destination;
}

template<typename T>
void WriteField(void* base, std::size_t offset, const T& value, const char* function) {
    void* const destination = WritableField(base, offset, sizeof(T), function);
    const ErrnoGuard savedErrno;
    if (!GuestCopyOut_nid_no_patch(destination, &value, sizeof(T)))
        GuestFault_nid_no_patch(function);
}

template<typename TMethod>
TMethod VirtualMethod(const void* object, std::size_t slot, const char* function) {
    const void* vtable = ReadField<const void*>(object, 0, function);
    const auto method = ReadField<TMethod>(vtable, slot, function);
    if (!IsExecutableAddress(reinterpret_cast<const void*>(method)))
        GuestFault_nid_no_patch(function);
    return method;
}

class SysLock {
public:
    SysLock() { _Locksyslock_nid_postfix(); }
    SysLock(const SysLock&) = delete;
    SysLock& operator=(const SysLock&) = delete;
    ~SysLock() { _Unlocksyslock_nid_postfix(); }
};

std::atomic<GuestLocale::Facet*> g_savedNarrowCodecvt{nullptr};

const GuestLocale::Facet* LocaleFacet(const GuestLocale::Implementation* locale, std::uint64_t index, const char* function) {
    if (index >= ReadField<std::uint64_t>(locale, offsetof(GuestLocale::Implementation, facetCount), function))
        return nullptr;
    const auto facets = ReadField<std::uintptr_t>(locale, offsetof(GuestLocale::Implementation, facets), function);
    const auto entry = facets + static_cast<std::uintptr_t>(index) * sizeof(GuestLocale::Facet*);
    return ReadField<const GuestLocale::Facet*>(reinterpret_cast<const void*>(entry), 0, function);
}

void ResetBufferPointers(void* self, const char* function) {
    struct BufferPointers {
        char* getFirst;
        char* putFirst;
        char** getFirstSlot;
        char** putFirstSlot;
        char* getNext;
        char* putNext;
        char** getNextSlot;
        char** putNextSlot;
        char* getEnd;
        char* putEnd;
        char** getEndSlot;
        char** putEndSlot;
    };
    static_assert(sizeof(BufferPointers) == offsetof(NarrowFilebuf, locale) - offsetof(NarrowFilebuf, getFirst));
    const auto base = reinterpret_cast<std::uintptr_t>(self);
    const auto slot = [base](std::size_t offset) { return reinterpret_cast<char**>(base + offset); };
    const BufferPointers pointers{
        nullptr, nullptr, slot(offsetof(NarrowFilebuf, getFirst)), slot(offsetof(NarrowFilebuf, putFirst)),
        nullptr, nullptr, slot(offsetof(NarrowFilebuf, getNext)), slot(offsetof(NarrowFilebuf, putNext)),
        nullptr, nullptr, slot(offsetof(NarrowFilebuf, getEnd)), slot(offsetof(NarrowFilebuf, putEnd))};
    WriteField(self, offsetof(NarrowFilebuf, getFirst), pointers, function);
}

bool ClassicLocaleName(const char* name, const char* function) {
    if (!name) return false;
    const char first = ReadField<char>(name, 0, function);
    if (first == '\0') return true;
    return first == 'C' && ReadField<char>(name, 1, function) == '\0';
}

std::uint64_t NarrowCodecvtIndex() {
    std::atomic_ref<std::uint64_t> slot(_ZNSt7codecvtIcc9_MbstatetE2idE_nid_postfix);
    if (slot.load() == 0) {
        const SysLock lock;
        if (slot.load() == 0)
            slot.store(static_cast<std::uint64_t>(++_ZNSt6locale2id7_Id_cntE_nid_postfix));
    }
    return slot.load();
}

GuestLocale::Facet* SavedNarrowCodecvt(GuestLocale::Facet* candidate) {
    const SysLock lock;
    GuestLocale::Facet* const saved = g_savedNarrowCodecvt.load();
    if (!saved && candidate)
        g_savedNarrowCodecvt.store(candidate);
    return saved;
}

const GuestLocale::Facet* DefaultNarrowCodecvt(const GuestLocale::Implementation* const* locale, const char* function) {
    if (GuestLocale::Facet* const saved = SavedNarrowCodecvt(nullptr))
        return saved;

    auto* created = static_cast<GuestLocale::Facet*>(_Znwm_nid_postfix(sizeof(GuestLocale::Facet)));
    bool classic = false;
    try {
        const auto* implementation = ReadField<const GuestLocale::Implementation*>(locale, 0, function);
        classic = ClassicLocaleName(
            ReadField<const char*>(implementation, offsetof(GuestLocale::Implementation, name), function), function);
    } catch (...) {
        _ZdlPv_nid_postfix(created);
        throw;
    }
    if (!classic) {
        _ZdlPv_nid_postfix(created);
        _ZSt15_Xruntime_errorPKc_nid_postfix("bad locale name");
    }

    _ZNSt7codecvtIcc9_MbstatetEC2Em_nid_postfix(created, 0);
    VirtualMethod<void (APS5_VABI*)(GuestLocale::Facet*)>(created, offsetof(GuestLocale::FacetVtable, retain), function)(created);
    if (GuestLocale::Facet* const saved = SavedNarrowCodecvt(created)) {
        _ZdlPv_nid_postfix(created);
        return saved;
    }
    _ZNSt6locale5facet9_RegisterEv_nid_postfix(created);
    return created;
}

void RequireHoldableGlobalLocale(const char* function) {
    const GuestLocale::Implementation* const global = _ZNSt6locale16_GetgloballocaleEv_nid_postfix();
    VirtualMethod<void (APS5_VABI*)(GuestLocale::Facet*)>(global, offsetof(GuestLocale::FacetVtable, deleteObject), function);
    VirtualMethod<void (APS5_VABI*)(GuestLocale::Facet*)>(global, offsetof(GuestLocale::FacetVtable, retain), function);
    VirtualMethod<GuestLocale::Facet* (APS5_VABI*)(GuestLocale::Facet*)>(global, offsetof(GuestLocale::FacetVtable, release), function);
}

const GuestLocale::Facet* UseNarrowCodecvt(const GuestLocale::Implementation* const* locale, GuestLocale::GlobalLocaleHold& global, const char* function) {
    const std::uint64_t index = NarrowCodecvtIndex();
    const auto* implementation = ReadField<const GuestLocale::Implementation*>(locale, 0, function);
    const GuestLocale::Facet* facet = LocaleFacet(implementation, index, function);
    if (!facet && ReadField<unsigned char>(implementation, offsetof(GuestLocale::Implementation, transparent), function) != 0) {
        RequireHoldableGlobalLocale(function);
        global.locale = LibcAcquireGlobalLocale_nid_no_patch();
        facet = LocaleFacet(global.locale, index, function);
    }
    return facet ? facet : DefaultNarrowCodecvt(locale, function);
}

template<typename TElement>
int Underflow(void* self, const char* function) {
    const auto* nextSlot = ReadField<const TElement* const*>(self, offsetof(NarrowFilebuf, getNextSlot), function);
    const auto* next = ReadField<const TElement*>(nextSlot, 0, function);
    if (next) {
        const auto* endSlot = ReadField<const TElement* const*>(self, offsetof(NarrowFilebuf, getEndSlot), function);
        const auto* end = ReadField<const TElement*>(endSlot, 0, function);
        if (reinterpret_cast<std::uintptr_t>(next) < reinterpret_cast<std::uintptr_t>(end))
            return ReadField<TElement>(next, 0, function);
    }

    const int element = VirtualMethod<int (APS5_VABI*)(void*)>(self, FilebufUflowSlot, function)(self);
    if (element == StreamEof)
        return StreamEof;
    VirtualMethod<int (APS5_VABI*)(void*, int)>(self, FilebufPbackfailSlot, function)(self, element);
    return element;
}

struct EndwriteRules {
    std::size_t wroteSomeOffset;
    bool startsOnlyOnOne;
    bool asksAlwaysNoconv;
    bool insideDestructor;
};

constexpr EndwriteRules NarrowEndwrite{offsetof(NarrowFilebuf, wroteSome), false, true, false};
constexpr EndwriteRules WideEndwrite{offsetof(WideFilebuf, wroteSome), true, false, false};
constexpr EndwriteRules WideEndwriteInDestructor{offsetof(WideFilebuf, wroteSome), true, false, true};

template<typename TCall>
auto TerminateOnGuestException(TCall call) -> decltype(call()) {
    try {
        return call();
    } catch (const GuestFaultError&) {
        throw;
    } catch (...) {
        _ZSt9terminatev_nid_postfix();
    }
}

bool Endwrite(void* self, const EndwriteRules& rules, const char* function) {
    if (!ReadField<const GuestLocale::Facet*>(self, offsetof(NarrowFilebuf, codecvt), function))
        return true;
    const auto pending = ReadField<unsigned char>(self, rules.wroteSomeOffset, function);
    if (rules.startsOnlyOnOne ? pending != 1 : pending == 0)
        return true;

    if (!rules.insideDestructor) {
        const auto overflow = VirtualMethod<int (APS5_VABI*)(void*, int)>(self, offsetof(GuestLocale::StreambufVtable, overflow), function);
        if (overflow(self, StreamEof) == StreamEof)
            return false;
    }

    auto* const state = reinterpret_cast<std::uint64_t*>(reinterpret_cast<std::uintptr_t>(self) + offsetof(NarrowFilebuf, state));
    std::string buffer(UnshiftGrowth, '\0');
    for (;;) {
        auto* const codecvt = ReadField<GuestLocale::Facet*>(self, offsetof(NarrowFilebuf, codecvt), function);
        if (rules.asksAlwaysNoconv) {
            const auto alwaysNoconv = VirtualMethod<unsigned char (APS5_VABI*)(const GuestLocale::Facet*)>(
                codecvt, offsetof(GuestLocale::CodecvtVtable, alwaysNoconv), function);
            if (alwaysNoconv(codecvt) != 0)
                return true;
        }

        const auto unshift = VirtualMethod<int (APS5_VABI*)(GuestLocale::Facet*, std::uint64_t*, char*, char*, char**)>(
            codecvt, offsetof(GuestLocale::CodecvtVtable, unshift), function);
        char* const first = buffer.data();
        char* const last = first + buffer.size();
        char* next = nullptr;
        const auto convert = [&] { return unshift(codecvt, state, first, last, &next); };
        const int result = rules.insideDestructor ? TerminateOnGuestException(convert) : convert();
        if (result == CodecvtOk)
            WriteField<unsigned char>(self, rules.wroteSomeOffset, 0, function);
        else if (result != CodecvtPartial)
            return result == CodecvtNoconv;

        if (reinterpret_cast<std::uintptr_t>(next) < reinterpret_cast<std::uintptr_t>(first) ||
            reinterpret_cast<std::uintptr_t>(next) > reinterpret_cast<std::uintptr_t>(last))
            throw std::invalid_argument(std::string(function) + ": unshift output end outside the buffer");
        const auto count = static_cast<std::size_t>(next - first);
        if (count != 0) {
            auto* const file = ReadField<FileStream*>(self, offsetof(NarrowFilebuf, file), function);
            if (!file)
                GuestFault_nid_no_patch(function);
            if (fwrite_nid_postfix(first, 1, count, file) != count)
                return false;
        }
        if (ReadField<unsigned char>(self, rules.wroteSomeOffset, function) == 0)
            return true;
        if (count == 0)
            buffer.append(UnshiftGrowth, '\0');
    }
}

void DestroyWideFilebuf(void* self, const char* function) {
    WritableField(self, offsetof(WideFilebuf, vtable), sizeof(void*), function);
    if (ReadField<FileStream*>(self, offsetof(WideFilebuf, file), function)) {
        auto* const firstSlot = ReadField<char**>(self, offsetof(WideFilebuf, getFirstSlot), function);
        const auto putback = reinterpret_cast<std::uintptr_t>(self) + offsetof(WideFilebuf, putback);
        if (ReadField<std::uintptr_t>(firstSlot, 0, function) == putback) {
            char* const first = ReadField<char*>(self, offsetof(WideFilebuf, savedGetFirst), function);
            char* const end = ReadField<char*>(self, offsetof(WideFilebuf, savedGetEnd), function);
            WriteField(firstSlot, 0, first, function);
            WriteField(ReadField<char**>(self, offsetof(WideFilebuf, getNextSlot), function), 0, first, function);
            WriteField(ReadField<char**>(self, offsetof(WideFilebuf, getEndSlot), function), 0, end, function);
        }
    }

    if (ReadField<unsigned char>(self, offsetof(WideFilebuf, closeFile), function) == 1) {
        if (ReadField<FileStream*>(self, offsetof(WideFilebuf, file), function)) {
            Endwrite(self, WideEndwriteInDestructor, function);
            if (auto* const file = ReadField<FileStream*>(self, offsetof(WideFilebuf, file), function))
                fclose_nid_postfix(file);
        }
        WriteField<unsigned char>(self, offsetof(WideFilebuf, closeFile), 0, function);
        WriteField<unsigned char>(self, offsetof(WideFilebuf, wroteSome), 0, function);
        ResetBufferPointers(self, function);
        WriteField<FileStream*>(self, offsetof(WideFilebuf, file), nullptr, function);
        WriteField<std::uint64_t>(self, offsetof(WideFilebuf, state), 0, function);
        WriteField<std::uint32_t>(self, offsetof(WideFilebuf, state) + sizeof(std::uint64_t), 0, function);
        WriteField<const GuestLocale::Facet*>(self, offsetof(WideFilebuf, codecvt), nullptr, function);
    }

    auto* const locale = ReadField<GuestLocale::Implementation**>(self, offsetof(WideFilebuf, locale), function);
    if (!locale || locale == &_ZSt21_sceLibcClassicLocale_nid_postfix)
        return;
    if (auto* const implementation = ReadField<GuestLocale::Facet*>(locale, 0, function)) {
        const auto release = VirtualMethod<GuestLocale::Facet* (APS5_VABI*)(GuestLocale::Facet*)>(
            implementation, offsetof(GuestLocale::FacetVtable, release), function);
        if (GuestLocale::Facet* const released = TerminateOnGuestException([&] { return release(implementation); }))
            VirtualMethod<void (APS5_VABI*)(GuestLocale::Facet*)>(released, offsetof(GuestLocale::FacetVtable, deleteObject), function)(released);
    }
    _ZdlPv_nid_postfix(locale);
}

}

extern "C" {

void APS5_VABI _ZNSt13basic_filebufIcSt11char_traitsIcEE5_LockEv_nid_postfix(void* self) {
    if (auto* stream = FilebufStream_nid_no_patch(self)) _Lockfilelock_nid_postfix(stream);
}

void APS5_VABI _ZNSt13basic_filebufIwSt11char_traitsIwEE5_LockEv_nid_postfix(void* self) {
    if (auto* stream = FilebufStream_nid_no_patch(self)) _Lockfilelock_nid_postfix(stream);
}

void APS5_VABI _ZNSt13basic_filebufIcSt11char_traitsIcEE7_UnlockEv_nid_postfix(void* self) {
    if (auto* stream = FilebufStream_nid_no_patch(self)) _Unlockfilelock_nid_postfix(stream);
}

void APS5_VABI _ZNSt13basic_filebufIwSt11char_traitsIwEE7_UnlockEv_nid_postfix(void* self) {
    if (auto* stream = FilebufStream_nid_no_patch(self)) _Unlockfilelock_nid_postfix(stream);
}

int APS5_VABI _ZNSt13basic_filebufIwSt11char_traitsIwEE4syncEv_nid_postfix(void* self) {
    FileStream* stream = FilebufStream_nid_no_patch(self);
    if (!stream)
        return 0;

    const GuestLocale::StreambufVtable* vtable = nullptr;
    if (!CopyInAtOffset(self, offsetof(GuestLocale::Streambuf, vtable), vtable) || !vtable)
        GuestFault_nid_no_patch(__func__);

    int (APS5_VABI *overflow)(GuestLocale::Streambuf*, int) = nullptr;
    if (!CopyInAtOffset(vtable, offsetof(GuestLocale::StreambufVtable, overflow), overflow) ||
        !IsExecutableAddress(reinterpret_cast<const void*>(overflow)))
        GuestFault_nid_no_patch(__func__);

    if (overflow(reinterpret_cast<GuestLocale::Streambuf*>(self), -1) == -1)
        return 0;

    return fflush_nid_postfix(stream) == 0 ? 0 : -1;
}

int APS5_VABI _ZNSt13basic_filebufIcSt11char_traitsIcEE9underflowEv_nid_postfix(void* self) {
    return Underflow<unsigned char>(self, __func__);
}

int APS5_VABI _ZNSt13basic_filebufIwSt11char_traitsIwEE9underflowEv_nid_postfix(void* self) {
    return Underflow<std::uint16_t>(self, __func__);
}

bool APS5_VABI _ZNSt13basic_filebufIcSt11char_traitsIcEE9_EndwriteEv_nid_postfix(void* self) {
    return Endwrite(self, NarrowEndwrite, __func__);
}

bool APS5_VABI _ZNSt13basic_filebufIwSt11char_traitsIwEE9_EndwriteEv_nid_postfix(void* self) {
    return Endwrite(self, WideEndwrite, __func__);
}

void APS5_VABI _ZNSt13basic_filebufIwSt11char_traitsIwEED2Ev_nid_postfix(void* self) {
    DestroyWideFilebuf(self, __func__);
}

void APS5_VABI _ZNSt13basic_filebufIwSt11char_traitsIwEED1Ev_nid_postfix(void* self) {
    DestroyWideFilebuf(self, __func__);
}

void APS5_VABI _ZNSt13basic_filebufIwSt11char_traitsIwEED0Ev_nid_postfix(void* self) {
    DestroyWideFilebuf(self, __func__);
    _ZdlPv_nid_postfix(self);
}

void APS5_VABI _ZNSt13basic_filebufIcSt11char_traitsIcEE5imbueERKSt6locale_nid_postfix(void* self, const GuestLocale::Implementation* const* locale) {
    GuestLocale::GlobalLocaleHold global;
    const GuestLocale::Facet* codecvt = UseNarrowCodecvt(locale, global, __func__);
    const auto alwaysNoconv = VirtualMethod<unsigned char (APS5_VABI*)(const GuestLocale::Facet*)>(
        codecvt, offsetof(GuestLocale::CodecvtVtable, alwaysNoconv), __func__);
    if (alwaysNoconv(codecvt) != 0)
        codecvt = nullptr;
    else
        ResetBufferPointers(self, __func__);
    WriteField(self, offsetof(NarrowFilebuf, codecvt), codecvt, __func__);
}

}
