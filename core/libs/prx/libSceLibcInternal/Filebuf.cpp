/* uflow, overflow, pbackfail and sync of basic_filebuf<char> derived from Microsoft STL stl/inc/__msvc_filebuf.hpp (7581ffdf333eb8d85f5daf254687a0cc332f9336)
 * https://github.com/microsoft/STL/blob/7581ffdf333eb8d85f5daf254687a0cc332f9336/stl/inc/__msvc_filebuf.hpp */
/* Copyright (c) Microsoft Corporation.
 * SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception */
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

struct NarrowFilebuf {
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
    char putback;
    unsigned char wroteSome;
    std::uint64_t state[2];
    unsigned char closeFile;
    FileStream* file;
};

static_assert(offsetof(NarrowFilebuf, getFirst) == 0x08);
static_assert(offsetof(NarrowFilebuf, getFirstSlot) == 0x18);
static_assert(offsetof(NarrowFilebuf, getNextSlot) == 0x38);
static_assert(offsetof(NarrowFilebuf, getEndSlot) == 0x58);
static_assert(offsetof(NarrowFilebuf, locale) == 0x68);
static_assert(offsetof(NarrowFilebuf, codecvt) == 0x80);
static_assert(offsetof(NarrowFilebuf, wroteSome) == 0x89);
static_assert(offsetof(NarrowFilebuf, state) == 0x90);
static_assert(offsetof(NarrowFilebuf, file) == 0xa8);
static_assert(offsetof(GuestLocale::Implementation, facets) == 0x10);
static_assert(offsetof(GuestLocale::Implementation, facetCount) == 0x18);
static_assert(offsetof(GuestLocale::Implementation, transparent) == 0x24);
static_assert(offsetof(GuestLocale::Implementation, name) == 0x28);
static_assert(offsetof(GuestLocale::FacetVtable, retain) == 0x10);
static_assert(offsetof(GuestLocale::CodecvtVtable, alwaysNoconv) == 0x20);
static_assert(offsetof(GuestLocale::CodecvtVtable, unshift) == 0x48);

constexpr std::size_t FilebufPbackfailSlot = 0x28;
constexpr std::size_t FilebufUflowSlot = 0x40;
constexpr int CodecvtError = 2;
constexpr std::size_t OverflowBytes = 32;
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

template<typename T>
void WriteField(void* base, std::size_t offset, const T& value, const char* function) {
    const auto address = reinterpret_cast<std::uintptr_t>(base);
    if (!base || offset > std::numeric_limits<std::uintptr_t>::max() - address)
        GuestFault_nid_no_patch(function);
    void* destination = reinterpret_cast<void*>(address + offset);
    if (!ValidSpan(destination, sizeof(T)))
        GuestFault_nid_no_patch(function);
    const ErrnoGuard savedErrno;
    bool writable = false;
    {
        const GuestArena::HostWrite guard(destination, sizeof(T));
        writable = guard.Open() && GuestWritable_nid_no_patch(destination, sizeof(T));
    }
    if (!writable || !GuestCopyOut_nid_no_patch(destination, &value, sizeof(T)))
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
    SysLock() { _Locksyslock_nid_no_patch(); }
    SysLock(const SysLock&) = delete;
    SysLock& operator=(const SysLock&) = delete;
    ~SysLock() { _Unlocksyslock_nid_no_patch(); }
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

    auto* created = static_cast<GuestLocale::Facet*>(_Znwm_nid_no_patch(sizeof(GuestLocale::Facet)));
    bool classic = false;
    try {
        const auto* implementation = ReadField<const GuestLocale::Implementation*>(locale, 0, function);
        classic = ClassicLocaleName(
            ReadField<const char*>(implementation, offsetof(GuestLocale::Implementation, name), function), function);
    } catch (...) {
        _ZdlPv_nid_no_patch(created);
        throw;
    }
    if (!classic) {
        _ZdlPv_nid_no_patch(created);
        _ZSt15_Xruntime_errorPKc_nid_postfix("bad locale name");
    }

    _ZNSt7codecvtIcc9_MbstatetEC2Em_nid_postfix(created, 0);
    VirtualMethod<void (APS5_VABI*)(GuestLocale::Facet*)>(created, offsetof(GuestLocale::FacetVtable, retain), function)(created);
    if (GuestLocale::Facet* const saved = SavedNarrowCodecvt(created)) {
        _ZdlPv_nid_no_patch(created);
        return saved;
    }
    _ZNSt6locale5facet9_RegisterEv_nid_no_patch(created);
    return created;
}

void RequireHoldableGlobalLocale(const char* function) {
    const GuestLocale::Implementation* const global = _ZNSt6locale16_GetgloballocaleEv_nid_no_patch();
    VirtualMethod<void (APS5_VABI*)(GuestLocale::Facet*)>(global, offsetof(GuestLocale::FacetVtable, deleteObject), function);
    VirtualMethod<void (APS5_VABI*)(GuestLocale::Facet*)>(global, offsetof(GuestLocale::FacetVtable, retain), function);
    VirtualMethod<GuestLocale::Facet* (APS5_VABI*)(GuestLocale::Facet*)>(global, offsetof(GuestLocale::FacetVtable, release), function);
}

char* BufferPointer(void* self, std::size_t slotOffset, const char* function) {
    return ReadField<char*>(ReadField<char**>(self, slotOffset, function), 0, function);
}

void SetBufferPointer(void* self, std::size_t slotOffset, char* value, const char* function) {
    WriteField(ReadField<char**>(self, slotOffset, function), 0, value, function);
}

void SetGetArea(void* self, char* first, char* next, char* end, const char* function) {
    SetBufferPointer(self, offsetof(NarrowFilebuf, getFirstSlot), first, function);
    SetBufferPointer(self, offsetof(NarrowFilebuf, getNextSlot), next, function);
    SetBufferPointer(self, offsetof(NarrowFilebuf, getEndSlot), end, function);
}

char* PutbackElement(void* self) {
    return static_cast<char*>(self) + offsetof(NarrowFilebuf, putback);
}

void ResetBack(void* self, const char* function) {
    if (BufferPointer(self, offsetof(NarrowFilebuf, getFirstSlot), function) != PutbackElement(self)) return;
    char* const first = ReadField<char*>(self, offsetof(NarrowFilebuf, savedGetFirst), function);
    char* const end = ReadField<char*>(self, offsetof(NarrowFilebuf, savedGetEnd), function);
    SetGetArea(self, first, first, end, function);
}

void SetBack(void* self, const char* function) {
    char* const putback = PutbackElement(self);
    char* const first = BufferPointer(self, offsetof(NarrowFilebuf, getFirstSlot), function);
    if (first != putback) {
        WriteField(self, offsetof(NarrowFilebuf, savedGetFirst), first, function);
        WriteField(self, offsetof(NarrowFilebuf, savedGetEnd), BufferPointer(self, offsetof(NarrowFilebuf, getEndSlot), function), function);
    }
    SetGetArea(self, putback, putback, putback + 1, function);
}

bool Below(const char* next, const char* end) {
    return next && reinterpret_cast<std::uintptr_t>(next) < reinterpret_cast<std::uintptr_t>(end);
}

std::uint64_t* FilebufState(void* self) {
    return reinterpret_cast<std::uint64_t*>(reinterpret_cast<std::uintptr_t>(self) + offsetof(NarrowFilebuf, state));
}

int Byte(char value) {
    return static_cast<unsigned char>(value);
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

}

extern "C" {

void APS5_VABI _ZNSt13basic_filebufIcSt11char_traitsIcEE5_LockEv_nid_postfix(void* self) {
    if (auto* stream = FilebufStream_nid_no_patch(self)) _Lockfilelock_nid_no_patch(stream);
}

void APS5_VABI _ZNSt13basic_filebufIwSt11char_traitsIwEE5_LockEv_nid_postfix(void* self) {
    if (auto* stream = FilebufStream_nid_no_patch(self)) _Lockfilelock_nid_no_patch(stream);
}

void APS5_VABI _ZNSt13basic_filebufIcSt11char_traitsIcEE7_UnlockEv_nid_postfix(void* self) {
    if (auto* stream = FilebufStream_nid_no_patch(self)) _Unlockfilelock_nid_no_patch(stream);
}

void APS5_VABI _ZNSt13basic_filebufIwSt11char_traitsIwEE7_UnlockEv_nid_postfix(void* self) {
    if (auto* stream = FilebufStream_nid_no_patch(self)) _Unlockfilelock_nid_no_patch(stream);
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

int APS5_VABI _ZNSt13basic_filebufIcSt11char_traitsIcEE5uflowEv_nid_postfix(void* self) {
    char* const next = BufferPointer(self, offsetof(NarrowFilebuf, getNextSlot), __func__);
    if (Below(next, BufferPointer(self, offsetof(NarrowFilebuf, getEndSlot), __func__))) {
        SetBufferPointer(self, offsetof(NarrowFilebuf, getNextSlot), next + 1, __func__);
        return Byte(ReadField<char>(next, 0, __func__));
    }
    auto* const file = ReadField<FileStream*>(self, offsetof(NarrowFilebuf, file), __func__);
    if (!file) return StreamEof;
    ResetBack(self, __func__);
    auto* const codecvt = ReadField<GuestLocale::Facet*>(self, offsetof(NarrowFilebuf, codecvt), __func__);
    if (!codecvt) return fgetc_nid_postfix(file);

    std::string bytes;
    for (;;) {
        const int byte = fgetc_nid_postfix(file);
        if (byte == StreamEof) return StreamEof;
        bytes.push_back(static_cast<char>(byte));

        const auto in = VirtualMethod<int (APS5_VABI*)(GuestLocale::Facet*, std::uint64_t*, const char*, const char*, const char**, char*, char*, char**)>(
            codecvt, offsetof(GuestLocale::CodecvtVtable, in), __func__);
        const char* source = bytes.data();
        char element = 0;
        char* destination = &element;
        const int result = in(codecvt, FilebufState(self), bytes.data(), bytes.data() + bytes.size(), &source, &element, &element + 1, &destination);
        if (result == CodecvtNoconv) return Byte(bytes.front());
        if (result != CodecvtOk && result != CodecvtPartial) return StreamEof;
        if (source < bytes.data() || source > bytes.data() + bytes.size())
            throw std::invalid_argument(std::string(__func__) + ": conversion input end outside the buffer");
        if (destination != &element) {
            for (auto left = bytes.data() + bytes.size() - source; left > 0; --left)
                ungetc_nid_postfix(Byte(source[left - 1]), file);
            return Byte(element);
        }
        bytes.erase(0, static_cast<std::size_t>(source - bytes.data()));
    }
}

int APS5_VABI _ZNSt13basic_filebufIcSt11char_traitsIcEE8overflowEi_nid_postfix(void* self, int character) {
    if (character == StreamEof) return 0;
    char* const next = BufferPointer(self, offsetof(NarrowFilebuf, putNextSlot), __func__);
    if (Below(next, BufferPointer(self, offsetof(NarrowFilebuf, putEndSlot), __func__))) {
        WriteField(next, 0, static_cast<char>(character), __func__);
        SetBufferPointer(self, offsetof(NarrowFilebuf, putNextSlot), next + 1, __func__);
        return character;
    }
    auto* const file = ReadField<FileStream*>(self, offsetof(NarrowFilebuf, file), __func__);
    if (!file) return StreamEof;
    ResetBack(self, __func__);
    const char element = static_cast<char>(character);
    auto* const codecvt = ReadField<GuestLocale::Facet*>(self, offsetof(NarrowFilebuf, codecvt), __func__);
    if (!codecvt) return fputc_nid_postfix(Byte(element), file) == StreamEof ? StreamEof : character;

    const auto out = VirtualMethod<int (APS5_VABI*)(GuestLocale::Facet*, std::uint64_t*, const char*, const char*, const char**, char*, char*, char**)>(
        codecvt, offsetof(GuestLocale::CodecvtVtable, out), __func__);
    char bytes[OverflowBytes];
    const char* source = &element;
    char* destination = bytes;
    const int result = out(codecvt, FilebufState(self), &element, &element + 1, &source, bytes, bytes + OverflowBytes, &destination);
    if (result == CodecvtNoconv) return fputc_nid_postfix(Byte(element), file) == StreamEof ? StreamEof : character;
    if (result != CodecvtOk && result != CodecvtPartial) return StreamEof;
    if (destination < bytes || destination > bytes + OverflowBytes)
        throw std::invalid_argument(std::string(__func__) + ": conversion output end outside the buffer");
    const auto count = static_cast<std::size_t>(destination - bytes);
    if (count != 0 && fwrite_nid_postfix(bytes, 1, count, file) != count) return StreamEof;
    WriteField<unsigned char>(self, offsetof(NarrowFilebuf, wroteSome), 1, __func__);
    return source != &element ? character : StreamEof;
}

int APS5_VABI _ZNSt13basic_filebufIcSt11char_traitsIcEE9pbackfailEi_nid_postfix(void* self, int character) {
    char* const next = BufferPointer(self, offsetof(NarrowFilebuf, getNextSlot), __func__);
    if (next && Below(BufferPointer(self, offsetof(NarrowFilebuf, getFirstSlot), __func__), next) &&
        (character == StreamEof || Byte(ReadField<char>(next - 1, 0, __func__)) == character)) {
        SetBufferPointer(self, offsetof(NarrowFilebuf, getNextSlot), next - 1, __func__);
        return character == StreamEof ? 0 : character;
    }
    auto* const file = ReadField<FileStream*>(self, offsetof(NarrowFilebuf, file), __func__);
    if (!file || character == StreamEof) return StreamEof;
    if (!ReadField<const GuestLocale::Facet*>(self, offsetof(NarrowFilebuf, codecvt), __func__) &&
        ungetc_nid_postfix(Byte(static_cast<char>(character)), file) != StreamEof)
        return character;
    if (next == PutbackElement(self)) return StreamEof;
    WriteField(self, offsetof(NarrowFilebuf, putback), static_cast<char>(character), __func__);
    SetBack(self, __func__);
    return character;
}

int APS5_VABI _ZNSt13basic_filebufIcSt11char_traitsIcEE4syncEv_nid_postfix(void* self) {
    auto* const file = ReadField<FileStream*>(self, offsetof(NarrowFilebuf, file), __func__);
    if (!file) return 0;
    const auto overflow = VirtualMethod<int (APS5_VABI*)(void*, int)>(self, offsetof(GuestLocale::StreambufVtable, overflow), __func__);
    if (overflow(self, StreamEof) == StreamEof) return 0;
    return fflush_nid_postfix(file) >= 0 ? 0 : -1;
}

int APS5_VABI _ZNSt13basic_filebufIcSt11char_traitsIcEE9underflowEv_nid_postfix(void* self) {
    const auto* nextSlot = ReadField<const unsigned char* const*>(self, offsetof(NarrowFilebuf, getNextSlot), __func__);
    const auto* next = ReadField<const unsigned char*>(nextSlot, 0, __func__);
    if (next) {
        const auto* endSlot = ReadField<const unsigned char* const*>(self, offsetof(NarrowFilebuf, getEndSlot), __func__);
        const auto* end = ReadField<const unsigned char*>(endSlot, 0, __func__);
        if (reinterpret_cast<std::uintptr_t>(next) < reinterpret_cast<std::uintptr_t>(end))
            return ReadField<unsigned char>(next, 0, __func__);
    }

    const int element = VirtualMethod<int (APS5_VABI*)(void*)>(self, FilebufUflowSlot, __func__)(self);
    if (element == StreamEof)
        return StreamEof;
    VirtualMethod<int (APS5_VABI*)(void*, int)>(self, FilebufPbackfailSlot, __func__)(self, element);
    return element;
}

bool APS5_VABI _ZNSt13basic_filebufIcSt11char_traitsIcEE9_EndwriteEv_nid_postfix(void* self) {
    if (!ReadField<const GuestLocale::Facet*>(self, offsetof(NarrowFilebuf, codecvt), __func__))
        return true;
    if (ReadField<unsigned char>(self, offsetof(NarrowFilebuf, wroteSome), __func__) == 0)
        return true;

    const auto overflow = VirtualMethod<int (APS5_VABI*)(void*, int)>(self, offsetof(GuestLocale::StreambufVtable, overflow), __func__);
    if (overflow(self, StreamEof) == StreamEof)
        return false;

    auto* const state = reinterpret_cast<std::uint64_t*>(reinterpret_cast<std::uintptr_t>(self) + offsetof(NarrowFilebuf, state));
    std::string buffer(UnshiftGrowth, '\0');
    for (;;) {
        auto* const codecvt = ReadField<GuestLocale::Facet*>(self, offsetof(NarrowFilebuf, codecvt), __func__);
        const auto alwaysNoconv = VirtualMethod<unsigned char (APS5_VABI*)(const GuestLocale::Facet*)>(
            codecvt, offsetof(GuestLocale::CodecvtVtable, alwaysNoconv), __func__);
        if (alwaysNoconv(codecvt) != 0)
            return true;

        const auto unshift = VirtualMethod<int (APS5_VABI*)(GuestLocale::Facet*, std::uint64_t*, char*, char*, char**)>(
            codecvt, offsetof(GuestLocale::CodecvtVtable, unshift), __func__);
        char* const first = buffer.data();
        char* const last = first + buffer.size();
        char* next = nullptr;
        const int result = unshift(codecvt, state, first, last, &next);
        if (result == CodecvtOk)
            WriteField<unsigned char>(self, offsetof(NarrowFilebuf, wroteSome), 0, __func__);
        else if (result != CodecvtPartial)
            return result == CodecvtNoconv;

        if (reinterpret_cast<std::uintptr_t>(next) < reinterpret_cast<std::uintptr_t>(first) ||
            reinterpret_cast<std::uintptr_t>(next) > reinterpret_cast<std::uintptr_t>(last))
            throw std::invalid_argument(std::string(__func__) + ": unshift output end outside the buffer");
        const auto count = static_cast<std::size_t>(next - first);
        if (count != 0) {
            auto* const file = ReadField<FileStream*>(self, offsetof(NarrowFilebuf, file), __func__);
            if (!file)
                GuestFault_nid_no_patch(__func__);
            if (fwrite_nid_no_patch(first, 1, count, file) != count)
                return false;
        }
        if (ReadField<unsigned char>(self, offsetof(NarrowFilebuf, wroteSome), __func__) == 0)
            return true;
        if (count == 0)
            buffer.append(UnshiftGrowth, '\0');
    }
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
