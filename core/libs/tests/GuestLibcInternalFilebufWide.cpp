#include "prx/libSceLibcInternal/include/InventoryExports6.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/FileStream.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include "tests/TemporaryFile.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <io.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

extern "C" {
extern GuestLocale::Implementation* _ZSt21_sceLibcClassicLocale_nid_postfix;
}

namespace {

using Destructor = void (APS5_VABI*)(void*);

static_assert(std::is_same_v<decltype(&_ZNSt13basic_filebufIwSt11char_traitsIwEE9underflowEv_nid_postfix), int (APS5_VABI*)(void*)>);
static_assert(std::is_same_v<decltype(&_ZNSt13basic_filebufIwSt11char_traitsIwEE9_EndwriteEv_nid_postfix), bool (APS5_VABI*)(void*)>);
static_assert(std::is_same_v<decltype(&_ZNSt13basic_filebufIwSt11char_traitsIwEED0Ev_nid_postfix), Destructor>);
static_assert(std::is_same_v<decltype(&_ZNSt13basic_filebufIwSt11char_traitsIwEED1Ev_nid_postfix), Destructor>);
static_assert(std::is_same_v<decltype(&_ZNSt13basic_filebufIwSt11char_traitsIwEED2Ev_nid_postfix), Destructor>);

struct Filebuf {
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
    void* locale;
    char* savedGetFirst;
    char* savedGetEnd;
    const void* codecvt;
    std::uint16_t putback;
    unsigned char wroteSome;
    std::array<unsigned char, 5> reserved;
    std::uint64_t state;
    std::uint32_t stateTail;
    std::uint32_t stateReserved;
    unsigned char closeFile;
    std::array<unsigned char, 7> reservedFile;
    FileStream* file;
    std::array<std::byte, 32> suffix;
};

static_assert(offsetof(Filebuf, getFirstSlot) == 0x18);
static_assert(offsetof(Filebuf, getNextSlot) == 0x38);
static_assert(offsetof(Filebuf, getEndSlot) == 0x58);
static_assert(offsetof(Filebuf, locale) == 0x68);
static_assert(offsetof(Filebuf, savedGetFirst) == 0x70);
static_assert(offsetof(Filebuf, codecvt) == 0x80);
static_assert(offsetof(Filebuf, putback) == 0x88);
static_assert(offsetof(Filebuf, wroteSome) == 0x8a);
static_assert(offsetof(Filebuf, state) == 0x90);
static_assert(offsetof(Filebuf, stateReserved) == 0x9c);
static_assert(offsetof(Filebuf, closeFile) == 0xa0);
static_assert(offsetof(Filebuf, file) == 0xa8);
static_assert(std::has_unique_object_representations_v<Filebuf>);

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "filebuf wide: %s\n", message);
    std::abort();
}

template <typename TCall>
void RequireGuestFault(TCall call, const char* message) {
    try {
        call();
    } catch (const std::runtime_error& error) {
        Require(std::string(error.what()).find("faults on") != std::string::npos, message);
        return;
    }
    Require(false, message);
}

template <typename TCall>
void RequireGuestFault(TCall call, const char* subject, const char* fault) {
    RequireGuestFault(call, (std::string(subject) + fault).c_str());
}

std::vector<void*> freed;

void* APS5_VABI TestAllocate(std::size_t size) { return std::malloc(size); }
void APS5_VABI TestFree(void* pointer) {
    if (pointer) freed.push_back(pointer);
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

struct UnshiftStep {
    int result;
    const char* output;
    int wroteSome;
};

std::vector<std::string> calls;
int uflowResult = 0;
int overflowResult = 0;
const void* overflowCodecvt = nullptr;
bool overflowReplacesCodecvt = false;
enum class Raise { Nothing, GuestException, GuestFault, NotImplemented };
Raise unshiftRaises = Raise::Nothing;
Raise releaseRaises = Raise::Nothing;
Raise deleteRaises = Raise::Nothing;
bool unwoundFromProbe = false;
bool unshiftClearsFile = false;
std::vector<UnshiftStep> unshiftSteps;
std::size_t unshiftPosition = 0;
std::vector<std::size_t> unshiftCapacities;
const void* unshiftState = nullptr;
bool unshiftLeavesNext = false;
GuestLocale::Facet* releaseResult = nullptr;

struct UnwindWitness {
    Raise raises;

    ~UnwindWitness() {
        if (raises != Raise::Nothing) unwoundFromProbe = true;
    }
};

void RaiseFromProbe(Raise kind) {
    if (kind == Raise::GuestException) _ZSt15_Xruntime_errorPKc_nid_postfix("thrown by the probe");
    if (kind == Raise::GuestFault) GuestFault_nid_no_patch("probe");
    if (kind == Raise::NotImplemented) NotImplemented_nid_no_patch("probe");
}

int APS5_VABI UflowProbe(void*) {
    calls.emplace_back("uflow");
    return uflowResult;
}

int APS5_VABI PbackfailProbe(void*, int character) {
    calls.emplace_back("pbackfail " + std::to_string(character));
    return -1;
}

int APS5_VABI OverflowProbe(void* self, int character) {
    calls.emplace_back("overflow " + std::to_string(character));
    if (overflowReplacesCodecvt) static_cast<Filebuf*>(self)->codecvt = overflowCodecvt;
    return overflowResult;
}

int APS5_VABI AlwaysNoconvProbe(const void*) {
    calls.emplace_back("always_noconv");
    return 1;
}

int APS5_VABI UnshiftProbe(void*, std::uint64_t* state, char* first, char* last, char** next) {
    const UnwindWitness witness{unshiftRaises};
    calls.emplace_back("unshift");
    RaiseFromProbe(unshiftRaises);
    Require(unshiftPosition < unshiftSteps.size(), "unshift is called only while the script has steps");
    const UnshiftStep step = unshiftSteps[unshiftPosition++];
    unshiftState = state;
    unshiftCapacities.push_back(static_cast<std::size_t>(last - first));
    const std::size_t length = std::strlen(step.output);
    Require(length <= static_cast<std::size_t>(last - first), "scripted unshift output fits the buffer");
    std::memcpy(first, step.output, length);
    if (!unshiftLeavesNext) *next = first + length;
    auto* self = reinterpret_cast<Filebuf*>(reinterpret_cast<unsigned char*>(state) - offsetof(Filebuf, state));
    if (step.wroteSome >= 0) self->wroteSome = static_cast<unsigned char>(step.wroteSome);
    if (unshiftClearsFile) self->file = nullptr;
    return step.result;
}

void APS5_VABI LocaleDestroyProbe(GuestLocale::Facet*) {}

void APS5_VABI LocaleDeleteProbe(GuestLocale::Facet* self) {
    const UnwindWitness witness{deleteRaises};
    calls.emplace_back(self->references == 7 ? "delete implementation" : "delete other");
    RaiseFromProbe(deleteRaises);
}

GuestLocale::Facet* APS5_VABI LocaleReleaseProbe(GuestLocale::Facet*) {
    const UnwindWitness witness{releaseRaises};
    calls.emplace_back("release");
    RaiseFromProbe(releaseRaises);
    return releaseResult;
}

std::array<std::uintptr_t, 16> streamVtable{};
std::array<std::uintptr_t, 11> facetVtable{};
const GuestLocale::FacetVtable localeVtable{LocaleDestroyProbe, LocaleDeleteProbe, LocaleDestroyProbe, LocaleReleaseProbe};
GuestLocale::Facet convertingFacet{reinterpret_cast<const GuestLocale::FacetVtable*>(facetVtable.data()), 1, 0};
GuestLocale::Facet implementation{&localeVtable, 7, 0};
GuestLocale::Facet otherImplementation{&localeVtable, 9, 0};

void ResetProbes() {
    calls.clear();
    freed.clear();
    uflowResult = 0;
    overflowResult = 0;
    overflowCodecvt = nullptr;
    overflowReplacesCodecvt = false;
    unshiftRaises = Raise::Nothing;
    releaseRaises = Raise::Nothing;
    deleteRaises = Raise::Nothing;
    unwoundFromProbe = false;
    unshiftClearsFile = false;
    unshiftSteps.clear();
    unshiftPosition = 0;
    unshiftCapacities.clear();
    unshiftState = nullptr;
    unshiftLeavesNext = false;
    releaseResult = nullptr;
}

Filebuf MakeObject() {
    Filebuf object;
    std::memset(static_cast<void*>(&object), 0xa5, sizeof(object));
    object.vtable = streamVtable.data();
    return object;
}

bool SameBytes(const Filebuf& left, const Filebuf& right) {
    return std::memcmp(&left, &right, sizeof(Filebuf)) == 0;
}

void SetGetArea(Filebuf& object, char* next, char* end) {
    object.getNext = next;
    object.getEnd = end;
    object.getNextSlot = &object.getNext;
    object.getEndSlot = &object.getEnd;
}

struct GuardedPages {
    unsigned char* base = nullptr;
    std::size_t pageSize = 4096;

    GuardedPages() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize ? static_cast<std::size_t>(info.dwPageSize) : 4096;
        base = static_cast<unsigned char*>(VirtualAlloc(nullptr, pageSize * 3, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(base != nullptr, "VirtualAlloc guarded pages");
        DWORD previous = 0;
        Require(VirtualProtect(Guard(), pageSize, PAGE_NOACCESS, &previous) != 0, "VirtualProtect guard");
#else
        const long size = sysconf(_SC_PAGESIZE);
        pageSize = size > 0 ? static_cast<std::size_t>(size) : 4096;
        void* mapped = mmap(nullptr, pageSize * 3, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED, "mmap guarded pages");
        base = static_cast<unsigned char*>(mapped);
        Require(mprotect(Guard(), pageSize, PROT_NONE) == 0, "mprotect guard");
#endif
        AllowWrites(false);
    }

    GuardedPages(const GuardedPages&) = delete;
    GuardedPages& operator=(const GuardedPages&) = delete;

    ~GuardedPages() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, pageSize * 3);
#endif
    }

    unsigned char* ReadOnly() const { return base + pageSize; }
    unsigned char* Guard() const { return base + pageSize * 2; }

    void AllowWrites(bool allowed) const {
#ifdef _WIN32
        DWORD previous = 0;
        Require(VirtualProtect(ReadOnly(), pageSize, allowed ? PAGE_READWRITE : PAGE_READONLY, &previous) != 0,
            "VirtualProtect read-only page");
#else
        Require(mprotect(ReadOnly(), pageSize, allowed ? PROT_READ | PROT_WRITE : PROT_READ) == 0, "mprotect read-only page");
#endif
    }

    template <typename TValue>
    TValue* Store(unsigned char* address, const TValue& value) const {
        Require(address >= base && address + sizeof(TValue) <= Guard(), "stored value lies in the accessible pages");
        AllowWrites(true);
        std::memcpy(address, &value, sizeof(TValue));
        AllowWrites(false);
        return reinterpret_cast<TValue*>(address);
    }
};

struct FaultyFacets {
    struct Case {
        GuestLocale::Facet* object;
        const char* fault;
    };

    std::array<std::uintptr_t, 11> emptySlots{};
    std::array<std::uintptr_t, 11> dataSlots{};
    GuestLocale::Facet withoutVtable{nullptr, 1, 0};
    GuestLocale::Facet unreadableVtable;
    GuestLocale::Facet nullMethod;
    GuestLocale::Facet dataMethod;
    GuestLocale::Facet* unreadable;

    FaultyFacets(const GuardedPages& pages, std::size_t slot)
        : unreadableVtable{reinterpret_cast<const GuestLocale::FacetVtable*>(pages.Guard()), 1, 0},
          nullMethod{reinterpret_cast<const GuestLocale::FacetVtable*>(emptySlots.data()), 1, 0},
          dataMethod{reinterpret_cast<const GuestLocale::FacetVtable*>(dataSlots.data()), 1, 0},
          unreadable(reinterpret_cast<GuestLocale::Facet*>(pages.Guard())) {
        dataSlots[slot] = reinterpret_cast<std::uintptr_t>(pages.ReadOnly());
    }

    FaultyFacets(const FaultyFacets&) = delete;
    FaultyFacets& operator=(const FaultyFacets&) = delete;

    std::array<Case, 5> Cases() {
        return {{{unreadable, "an unreadable object"},
            {&withoutVtable, "a null vtable"},
            {&unreadableVtable, "an unreadable vtable"},
            {&nullMethod, "a null function in the called slot"},
            {&dataMethod, "a non-executable function in the called slot"}}};
    }
};

class WatchedFile {
public:
    WatchedFile() : stream(TemporaryFile::Open()) {
#ifdef _WIN32
        descriptor = ::_dup(::_fileno(stream.GetHandle()));
#else
        descriptor = ::dup(::fileno(stream.GetHandle()));
#endif
        Require(descriptor >= 0, "duplicated the stream descriptor");
    }

    WatchedFile(const WatchedFile&) = delete;
    WatchedFile& operator=(const WatchedFile&) = delete;

    ~WatchedFile() {
#ifdef _WIN32
        ::_close(descriptor);
#else
        ::close(descriptor);
#endif
    }

    std::string Contents() {
        if (stream.IsOpen()) Require(fflush_nid_postfix(&stream) == 0, "flushed the stream before reading it back");
        std::array<char, 256> bytes{};
#ifdef _WIN32
        Require(::_lseeki64(descriptor, 0, SEEK_SET) == 0, "rewound the duplicated descriptor");
        const long count = ::_read(descriptor, bytes.data(), static_cast<unsigned>(bytes.size()));
        Require(::_lseeki64(descriptor, 0, SEEK_END) >= 0, "moved the duplicated descriptor back to the end");
#else
        const long count = static_cast<long>(::pread(descriptor, bytes.data(), bytes.size(), 0));
#endif
        Require(count >= 0, "read the stream descriptor back");
        return std::string(bytes.data(), static_cast<std::size_t>(count));
    }

    FileStream stream;

private:
    int descriptor = -1;
};

std::FILE* OpenReadOnly() {
#ifdef _WIN32
    return std::fopen("NUL", "rb");
#else
    return std::fopen("/dev/null", "rb");
#endif
}

void CheckUnderflow(const GuardedPages& pages) {
    std::uint16_t text[] = {0x61, 0xffee, 0x63};
    ResetProbes();
    Filebuf object = MakeObject();
    SetGetArea(object, reinterpret_cast<char*>(text + 1), reinterpret_cast<char*>(text + 3));
    Filebuf original = object;
    errno = 31;
    Require(_ZNSt13basic_filebufIwSt11char_traitsIwEE9underflowEv_nid_postfix(&object) == 0xffee,
        "underflow returns the buffered 16-bit element");
    Require(errno == 31 && calls.empty() && SameBytes(object, original),
        "underflow on buffered input calls no virtual and leaves the object and errno unchanged");

    struct Area { char* next; char* end; };
    char* const middle = reinterpret_cast<char*>(text + 1);
    for (const Area& area : {Area{nullptr, nullptr}, Area{nullptr, middle}, Area{middle, middle}, Area{middle, nullptr}}) {
        ResetProbes();
        SetGetArea(object, area.next, area.end);
        original = object;
        uflowResult = 0x1f3c8;
        Require(_ZNSt13basic_filebufIwSt11char_traitsIwEE9underflowEv_nid_postfix(&object) == 0x1f3c8 &&
            calls == std::vector<std::string>({"uflow", "pbackfail 127944"}) && SameBytes(object, original),
            "underflow on an exhausted get area calls uflow, then pbackfail with its result, and returns it");
    }
    ResetProbes();
    uflowResult = -1;
    Require(_ZNSt13basic_filebufIwSt11char_traitsIwEE9underflowEv_nid_postfix(&object) == -1 &&
        calls == std::vector<std::string>({"uflow"}), "underflow returns eof without pbackfail when uflow fails");

    ResetProbes();
    uflowResult = 'q';
    RequireGuestFault([] { _ZNSt13basic_filebufIwSt11char_traitsIwEE9underflowEv_nid_postfix(nullptr); },
        "underflow faults on a null object");
    SetGetArea(object, middle, middle + 2);
    object.getNextSlot = nullptr;
    RequireGuestFault([&] { _ZNSt13basic_filebufIwSt11char_traitsIwEE9underflowEv_nid_postfix(&object); },
        "underflow faults on a null next slot");
    SetGetArea(object, middle, middle + 2);
    object.getEndSlot = nullptr;
    RequireGuestFault([&] { _ZNSt13basic_filebufIwSt11char_traitsIwEE9underflowEv_nid_postfix(&object); },
        "underflow faults on a null end slot");
    RequireGuestFault([&] { _ZNSt13basic_filebufIwSt11char_traitsIwEE9underflowEv_nid_postfix(pages.Guard() - offsetof(Filebuf, getNextSlot)); },
        "underflow faults on an object whose next slot pointer is unreadable");
    SetGetArea(object, middle, middle + 2);
    object.getNextSlot = reinterpret_cast<char**>(pages.Guard());
    RequireGuestFault([&] { _ZNSt13basic_filebufIwSt11char_traitsIwEE9underflowEv_nid_postfix(&object); },
        "underflow faults on an unreadable next slot");
    SetGetArea(object, middle, middle + 2);
    object.getEndSlot = reinterpret_cast<char**>(pages.Guard());
    RequireGuestFault([&] { _ZNSt13basic_filebufIwSt11char_traitsIwEE9underflowEv_nid_postfix(&object); },
        "underflow faults on an unreadable end slot");
    SetGetArea(object, reinterpret_cast<char*>(pages.Guard() - 1), reinterpret_cast<char*>(pages.Guard() + 1));
    RequireGuestFault([&] { _ZNSt13basic_filebufIwSt11char_traitsIwEE9underflowEv_nid_postfix(&object); },
        "underflow faults on an element that ends in unreadable memory");
    SetGetArea(object, nullptr, nullptr);
    object.vtable = nullptr;
    RequireGuestFault([&] { _ZNSt13basic_filebufIwSt11char_traitsIwEE9underflowEv_nid_postfix(&object); },
        "underflow faults on a null vtable");
    object.vtable = pages.Guard();
    RequireGuestFault([&] { _ZNSt13basic_filebufIwSt11char_traitsIwEE9underflowEv_nid_postfix(&object); },
        "underflow faults on an unreadable vtable");
    std::array<std::uintptr_t, 16> slots{};
    object.vtable = slots.data();
    RequireGuestFault([&] { _ZNSt13basic_filebufIwSt11char_traitsIwEE9underflowEv_nid_postfix(&object); },
        "underflow faults on a null uflow");
    slots[8] = reinterpret_cast<std::uintptr_t>(pages.ReadOnly());
    RequireGuestFault([&] { _ZNSt13basic_filebufIwSt11char_traitsIwEE9underflowEv_nid_postfix(&object); },
        "underflow faults on a non-executable uflow");
    Require(calls.empty(), "the underflow faults so far called nothing");
    slots[8] = reinterpret_cast<std::uintptr_t>(&UflowProbe);
    RequireGuestFault([&] { _ZNSt13basic_filebufIwSt11char_traitsIwEE9underflowEv_nid_postfix(&object); },
        "underflow faults on a null pbackfail after uflow succeeded");
    slots[5] = reinterpret_cast<std::uintptr_t>(pages.ReadOnly());
    RequireGuestFault([&] { _ZNSt13basic_filebufIwSt11char_traitsIwEE9underflowEv_nid_postfix(&object); },
        "underflow faults on a non-executable pbackfail after uflow succeeded");
    Require(calls == std::vector<std::string>({"uflow", "uflow"}), "pbackfail is looked up only after uflow returned an element");
}

template <typename TCall>
bool ThrowsGuestException(TCall call) {
    try {
        call();
    } catch (const std::runtime_error& error) {
        using GuestWhat = const char* (APS5_VABI*)(const void*);
        const auto* table = *reinterpret_cast<const void* const* const*>(&error);
        if (std::strcmp(static_cast<const LibcException::TypeRecord*>(table[-1])->name, "St13runtime_error") != 0) return false;
        return std::strcmp(std::bit_cast<GuestWhat>(table[2])(&error), "thrown by the probe") == 0;
    }
    return false;
}

Filebuf MakeWriter(FileStream* file) {
    Filebuf object = MakeObject();
    object.codecvt = &convertingFacet;
    object.wroteSome = 1;
    object.file = file;
    return object;
}

void CheckEndwriteEntry() {
    ResetProbes();
    Filebuf object = MakeWriter(nullptr);
    object.codecvt = nullptr;
    Filebuf original = object;
    Require(_ZNSt13basic_filebufIwSt11char_traitsIwEE9_EndwriteEv_nid_postfix(&object) && calls.empty() &&
        SameBytes(object, original), "_Endwrite without a codecvt succeeds without any call");
    for (const unsigned char flag : {0, 2, 0x80, 0xff}) {
        object = MakeWriter(nullptr);
        object.wroteSome = flag;
        original = object;
        Require(_ZNSt13basic_filebufIwSt11char_traitsIwEE9_EndwriteEv_nid_postfix(&object) && calls.empty() &&
            SameBytes(object, original), "_Endwrite starts only when the pending flag is exactly 1");
    }

    WatchedFile file;
    object = MakeWriter(&file.stream);
    original = object;
    overflowResult = -1;
    Require(!_ZNSt13basic_filebufIwSt11char_traitsIwEE9_EndwriteEv_nid_postfix(&object) &&
        calls == std::vector<std::string>({"overflow -1"}) && SameBytes(object, original),
        "_Endwrite fails without touching the codecvt when overflow(eof) fails");
}

void CheckEndwriteLoop() {
    WatchedFile file;
    ResetProbes();
    Filebuf object = MakeWriter(&file.stream);
    Filebuf expected = object;
    expected.wroteSome = 0;
    unshiftSteps = {{0, "end", -1}};
    Require(_ZNSt13basic_filebufIwSt11char_traitsIwEE9_EndwriteEv_nid_postfix(&object) && SameBytes(object, expected),
        "a completed unshift clears only the pending flag");
    Require(calls == std::vector<std::string>({"overflow -1", "unshift"}),
        "_Endwrite flushes with overflow(eof) and unshifts without asking always_noconv");
    Require(unshiftState == &object.state && unshiftCapacities == std::vector<std::size_t>({8}),
        "unshift receives the filebuf conversion state and an 8-byte buffer");
    Require(file.Contents() == "end", "_Endwrite writes the shift sequence to the file");

    ResetProbes();
    object = MakeWriter(&file.stream);
    unshiftSteps = {{1, "12345678", 0x40}, {1, "", -1}, {1, "abcdefghijklmnop", -1}, {0, "Z", -1}};
    Require(_ZNSt13basic_filebufIwSt11char_traitsIwEE9_EndwriteEv_nid_postfix(&object) && object.wroteSome == 0,
        "_Endwrite repeats unshift while it reports partial and the pending flag is not zero");
    Require(unshiftCapacities == std::vector<std::size_t>({8, 8, 16, 16}),
        "the unshift buffer grows by 8 bytes only after a partial step without output");
    Require(file.Contents() == "end12345678abcdefghijklmnopZ", "every partial output reaches the file in order");

    ResetProbes();
    object = MakeWriter(&file.stream);
    unshiftSteps = {{1, "ab", 0}, {0, "never", -1}};
    Require(_ZNSt13basic_filebufIwSt11char_traitsIwEE9_EndwriteEv_nid_postfix(&object) && unshiftPosition == 1,
        "_Endwrite stops after a partial step once the pending flag is clear");

    ResetProbes();
    object = MakeWriter(&file.stream);
    Filebuf original = object;
    unshiftSteps = {{3, "ignored", -1}};
    Require(_ZNSt13basic_filebufIwSt11char_traitsIwEE9_EndwriteEv_nid_postfix(&object) && SameBytes(object, original),
        "_Endwrite succeeds and keeps the pending flag when unshift reports noconv");
    for (const int result : {2, 4, -1}) {
        ResetProbes();
        unshiftSteps = {{result, "ignored", -1}};
        Require(!_ZNSt13basic_filebufIwSt11char_traitsIwEE9_EndwriteEv_nid_postfix(&object) && SameBytes(object, original),
            "_Endwrite fails when unshift reports an error");
    }
    Require(file.Contents() == "end12345678abcdefghijklmnopZab", "noconv and error results write nothing");

    ResetProbes();
    GuestLocale::Facet stale{nullptr, 1, 0};
    object.codecvt = &stale;
    overflowReplacesCodecvt = true;
    overflowCodecvt = &convertingFacet;
    unshiftSteps = {{3, "", -1}};
    Require(_ZNSt13basic_filebufIwSt11char_traitsIwEE9_EndwriteEv_nid_postfix(&object) && object.codecvt == &convertingFacet,
        "_Endwrite reads the codecvt again after overflow");

    ResetProbes();
    object = MakeWriter(&file.stream);
    unshiftRaises = Raise::GuestException;
    Require(ThrowsGuestException([&] { _ZNSt13basic_filebufIwSt11char_traitsIwEE9_EndwriteEv_nid_postfix(&object); }),
        "an exception from do_unshift leaves the exported _Endwrite");

    FileStream readOnly(OpenReadOnly());
    ResetProbes();
    object = MakeWriter(&readOnly);
    unshiftSteps = {{0, "lost", -1}};
    Require(!_ZNSt13basic_filebufIwSt11char_traitsIwEE9_EndwriteEv_nid_postfix(&object) && object.wroteSome == 0,
        "_Endwrite fails when the file does not take the output, after clearing the pending flag");
}

void CheckEndwriteRejectsAndFaults(const GuardedPages& pages) {
    WatchedFile file;
    ResetProbes();
    Filebuf object = MakeWriter(&file.stream);
    unshiftSteps = {{1, "abc", -1}};
    unshiftLeavesNext = true;
    bool rejected = false;
    try {
        _ZNSt13basic_filebufIwSt11char_traitsIwEE9_EndwriteEv_nid_postfix(&object);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    Require(rejected && file.Contents().empty(), "_Endwrite throws when unshift leaves its output end outside the buffer");

    RequireGuestFault([] { _ZNSt13basic_filebufIwSt11char_traitsIwEE9_EndwriteEv_nid_postfix(nullptr); },
        "_Endwrite faults on a null object");
    RequireGuestFault([&] { _ZNSt13basic_filebufIwSt11char_traitsIwEE9_EndwriteEv_nid_postfix(pages.Guard() - offsetof(Filebuf, codecvt)); },
        "_Endwrite faults on an object whose codecvt pointer is unreadable");
    ResetProbes();
    object = MakeWriter(nullptr);
    unshiftSteps = {{0, "x", -1}};
    RequireGuestFault([&] { _ZNSt13basic_filebufIwSt11char_traitsIwEE9_EndwriteEv_nid_postfix(&object); },
        "_Endwrite faults when output is pending for a null FILE");
    ResetProbes();
    object = MakeWriter(&file.stream);
    object.vtable = nullptr;
    RequireGuestFault([&] { _ZNSt13basic_filebufIwSt11char_traitsIwEE9_EndwriteEv_nid_postfix(&object); },
        "_Endwrite faults on a null vtable");
    ResetProbes();
    object = MakeWriter(&file.stream);
    overflowReplacesCodecvt = true;
    RequireGuestFault([&] { _ZNSt13basic_filebufIwSt11char_traitsIwEE9_EndwriteEv_nid_postfix(&object); },
        "_Endwrite faults when overflow cleared the codecvt");
    ResetProbes();
    object = MakeWriter(&file.stream);
    object.vtable = pages.Guard();
    RequireGuestFault([&] { _ZNSt13basic_filebufIwSt11char_traitsIwEE9_EndwriteEv_nid_postfix(&object); },
        "_Endwrite faults on an unreadable vtable");
    std::array<std::uintptr_t, 16> slots{};
    object.vtable = slots.data();
    RequireGuestFault([&] { _ZNSt13basic_filebufIwSt11char_traitsIwEE9_EndwriteEv_nid_postfix(&object); },
        "_Endwrite faults on a null overflow");
    slots[4] = reinterpret_cast<std::uintptr_t>(pages.ReadOnly());
    RequireGuestFault([&] { _ZNSt13basic_filebufIwSt11char_traitsIwEE9_EndwriteEv_nid_postfix(&object); },
        "_Endwrite faults on a non-executable overflow");
    Require(calls.empty(), "_Endwrite calls nothing when it cannot reach overflow");

    FaultyFacets codecvts(pages, 9);
    for (const FaultyFacets::Case& faulty : codecvts.Cases()) {
        ResetProbes();
        object = MakeWriter(&file.stream);
        object.codecvt = faulty.object;
        const Filebuf original = object;
        RequireGuestFault([&] { _ZNSt13basic_filebufIwSt11char_traitsIwEE9_EndwriteEv_nid_postfix(&object); },
            "after overflow _Endwrite faults on a codecvt with ", faulty.fault);
        Require(calls == std::vector<std::string>({"overflow -1"}) && SameBytes(object, original),
            "a codecvt fault follows overflow and leaves the object unchanged");
    }

    ResetProbes();
    unshiftSteps = {{0, "x", -1}};
    Filebuf* const fixed = pages.Store(pages.ReadOnly(), MakeWriter(&file.stream));
    const Filebuf original = *fixed;
    RequireGuestFault([&] { _ZNSt13basic_filebufIwSt11char_traitsIwEE9_EndwriteEv_nid_postfix(fixed); },
        "_Endwrite faults when it cannot clear the pending flag after unshift reported ok");
    Require(calls == std::vector<std::string>({"overflow -1", "unshift"}) && SameBytes(*fixed, original),
        "the pending flag fault follows do_unshift and leaves the object unchanged");
    Require(file.Contents().empty(), "the faulting calls wrote nothing");
}

void MakeIdle(Filebuf& object) {
    object = MakeObject();
    object.getFirstSlot = &object.getFirst;
    object.getNextSlot = &object.getNext;
    object.getEndSlot = &object.getEnd;
    object.locale = nullptr;
    object.codecvt = nullptr;
    object.wroteSome = 0;
    object.closeFile = 0;
    object.file = nullptr;
}

Filebuf ClosedState(const Filebuf& before, Filebuf* address) {
    Filebuf expected = before;
    expected.closeFile = 0;
    expected.wroteSome = 0;
    expected.getFirst = nullptr;
    expected.putFirst = nullptr;
    expected.getNext = nullptr;
    expected.putNext = nullptr;
    expected.getEnd = nullptr;
    expected.putEnd = nullptr;
    expected.getFirstSlot = &address->getFirst;
    expected.putFirstSlot = &address->putFirst;
    expected.getNextSlot = &address->getNext;
    expected.putNextSlot = &address->putNext;
    expected.getEndSlot = &address->getEnd;
    expected.putEndSlot = &address->putEnd;
    expected.file = nullptr;
    expected.state = 0;
    expected.stateTail = 0;
    expected.codecvt = nullptr;
    return expected;
}

void CheckDestructor(Destructor destroy, const GuardedPages& pages) {
    char text[] = "saved get area";
    ResetProbes();
    Filebuf object;
    MakeIdle(object);
    Filebuf original = object;
    errno = 17;
    destroy(&object);
    Require(SameBytes(object, original) && calls.empty() && freed.empty() && errno == 17,
        "destroying a closed filebuf without a locale changes nothing, the vtable pointer included");

    WatchedFile kept;
    MakeIdle(object);
    object.file = &kept.stream;
    object.getFirst = reinterpret_cast<char*>(&object.putback);
    object.savedGetFirst = text;
    object.savedGetEnd = text + 5;
    Filebuf expected = object;
    expected.getFirst = text;
    expected.getNext = text;
    expected.getEnd = text + 5;
    destroy(&object);
    Require(SameBytes(object, expected) && kept.stream.IsOpen(),
        "the destructor restores a get area that points at the putback element and leaves a file it does not own open");

    MakeIdle(object);
    object.getFirst = reinterpret_cast<char*>(&object.putback);
    original = object;
    destroy(&object);
    Require(SameBytes(object, original), "the get area is not restored when no file is open");

    for (const unsigned char flag : {2, 0x80, 0xff}) {
        MakeIdle(object);
        object.file = &kept.stream;
        object.closeFile = flag;
        original = object;
        destroy(&object);
        Require(SameBytes(object, original) && kept.stream.IsOpen(), "the destructor closes only when the close flag is exactly 1");
    }

    WatchedFile owned;
    ResetProbes();
    MakeIdle(object);
    object.file = &owned.stream;
    object.closeFile = 1;
    object.codecvt = &convertingFacet;
    object.wroteSome = 1;
    object.getFirst = reinterpret_cast<char*>(&object.putback);
    unshiftSteps = {{0, "bye", -1}};
    expected = ClosedState(object, &object);
    destroy(&object);
    Require(calls == std::vector<std::string>({"unshift"}),
        "the destructor ends the write without calling the object's own overflow");
    Require(!owned.stream.IsOpen() && owned.Contents() == "bye", "the destructor writes the shift sequence and closes the file it owns");
    Require(SameBytes(object, expected),
        "closing clears both flags, the file, the codecvt and the first 12 state bytes, and resets the buffer pointers");

    ResetProbes();
    MakeIdle(object);
    object.closeFile = 1;
    object.codecvt = &convertingFacet;
    object.wroteSome = 1;
    expected = ClosedState(object, &object);
    destroy(&object);
    Require(calls.empty() && SameBytes(object, expected), "with the close flag set and no file the destructor only clears the state");

    WatchedFile failing;
    ResetProbes();
    MakeIdle(object);
    object.file = &failing.stream;
    object.closeFile = 1;
    object.codecvt = &convertingFacet;
    object.wroteSome = 1;
    unshiftSteps = {{2, "", -1}};
    expected = ClosedState(object, &object);
    destroy(&object);
    Require(calls == std::vector<std::string>({"unshift"}) && SameBytes(object, expected) && !failing.stream.IsOpen(),
        "the destructor closes the file and clears the state when ending the write fails");

    WatchedFile unstarted;
    ResetProbes();
    MakeIdle(object);
    object.file = &unstarted.stream;
    object.closeFile = 1;
    object.codecvt = &convertingFacet;
    object.wroteSome = 2;
    expected = ClosedState(object, &object);
    destroy(&object);
    Require(calls.empty() && SameBytes(object, expected) && !unstarted.stream.IsOpen(),
        "with a pending flag other than 1 the destructor closes the file without calling do_unshift");

    ResetProbes();
    MakeIdle(object);
    object.file = &kept.stream;
    object.closeFile = 1;
    object.codecvt = &convertingFacet;
    object.wroteSome = 1;
    unshiftSteps = {{3, "", -1}};
    unshiftClearsFile = true;
    expected = ClosedState(object, &object);
    errno = 23;
    destroy(&object);
    Require(calls == std::vector<std::string>({"unshift"}) && SameBytes(object, expected) && kept.stream.IsOpen() && errno == 23,
        "a file pointer cleared while the write ended is not closed and errno stays as it was");

    WatchedFile unusable;
    ResetProbes();
    MakeIdle(object);
    object.vtable = nullptr;
    object.file = &unusable.stream;
    object.closeFile = 1;
    object.codecvt = &convertingFacet;
    object.wroteSome = 1;
    unshiftSteps = {{0, "end", -1}};
    expected = ClosedState(object, &object);
    destroy(&object);
    Require(SameBytes(object, expected) && !unusable.stream.IsOpen() && unusable.Contents() == "end",
        "the destructor needs no usable vtable in the object, even with a shift sequence pending");

    WatchedFile diagnosed;
    ResetProbes();
    MakeIdle(object);
    object.file = &diagnosed.stream;
    object.closeFile = 1;
    object.codecvt = &convertingFacet;
    object.wroteSome = 1;
    GuestLocale::Facet* heldImplementation = &implementation;
    object.locale = &heldImplementation;
    unshiftSteps = {{1, "abc", -1}};
    unshiftLeavesNext = true;
    bool rejected = false;
    try {
        destroy(&object);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    Require(rejected && diagnosed.stream.IsOpen() && calls == std::vector<std::string>({"unshift"}) && freed.empty(),
        "an unshift output end outside the buffer throws from the destructor before it closes the file or releases the locale");
    ResetProbes();
    unshiftRaises = Raise::GuestFault;
    RequireGuestFault([&] { destroy(&object); }, "a fault raised inside do_unshift leaves the destructor as a fault");
    Require(diagnosed.stream.IsOpen() && diagnosed.Contents().empty(), "the diagnosed destructor calls wrote and closed nothing");

    ResetProbes();
    MakeIdle(object);
    object.locale = &_ZSt21_sceLibcClassicLocale_nid_postfix;
    original = object;
    destroy(&object);
    Require(SameBytes(object, original) && calls.empty() && freed.empty(), "the classic locale object is not released");

    for (GuestLocale::Facet* released : {static_cast<GuestLocale::Facet*>(nullptr), &implementation, &otherImplementation}) {
        ResetProbes();
        auto* const locale = static_cast<GuestLocale::Facet**>(std::malloc(sizeof(GuestLocale::Facet*)));
        *locale = &implementation;
        MakeIdle(object);
        object.locale = locale;
        original = object;
        releaseResult = released;
        destroy(&object);
        std::vector<std::string> expectedCalls{"release"};
        if (released) expectedCalls.emplace_back(released == &implementation ? "delete implementation" : "delete other");
        Require(calls == expectedCalls, "the destructor releases the locale implementation and deletes what the release returns");
        Require(freed == std::vector<void*>({locale}) && SameBytes(object, original),
            "the destructor frees its own locale object and leaves the pointer in place");
    }
    ResetProbes();
    auto* const emptyLocale = static_cast<GuestLocale::Facet**>(std::malloc(sizeof(GuestLocale::Facet*)));
    *emptyLocale = nullptr;
    MakeIdle(object);
    object.locale = emptyLocale;
    destroy(&object);
    Require(calls.empty() && freed == std::vector<void*>({emptyLocale}), "a locale object without an implementation is only freed");

    for (const Raise raised : {Raise::GuestFault, Raise::GuestException}) {
        ResetProbes();
        auto* const locale = static_cast<GuestLocale::Facet**>(std::malloc(sizeof(GuestLocale::Facet*)));
        *locale = &implementation;
        MakeIdle(object);
        object.locale = locale;
        if (raised == Raise::GuestFault) {
            releaseRaises = raised;
            RequireGuestFault([&] { destroy(&object); }, "a fault raised inside the locale release leaves the destructor as a fault");
        } else {
            releaseResult = &otherImplementation;
            deleteRaises = raised;
            Require(ThrowsGuestException([&] { destroy(&object); }) && calls == std::vector<std::string>({"release", "delete other"}),
                "an exception from the deleting destructor of the released implementation leaves the destructor");
        }
        Require(freed.empty(), "the locale object is not freed when its release does not complete");
        std::free(locale);
    }

    ResetProbes();
    RequireGuestFault([&] { destroy(nullptr); }, "the destructor faults on a null object");
    RequireGuestFault([&] { destroy(pages.ReadOnly()); }, "the destructor faults on an object it could not write its vtable pointer to");
    MakeIdle(object);
    object.file = &kept.stream;
    object.getFirstSlot = nullptr;
    RequireGuestFault([&] { destroy(&object); }, "the destructor faults on a null get-first slot while a file is open");
    MakeIdle(object);
    object.file = &kept.stream;
    object.getFirstSlot = reinterpret_cast<char**>(pages.Guard());
    RequireGuestFault([&] { destroy(&object); }, "the destructor faults on an unreadable get-first slot while a file is open");

    const auto makeRestorable = [&] {
        MakeIdle(object);
        object.file = &kept.stream;
        object.getFirst = reinterpret_cast<char*>(&object.putback);
        object.savedGetFirst = text;
        object.savedGetEnd = text + 5;
    };
    makeRestorable();
    object.getFirstSlot = pages.Store(pages.ReadOnly() + pages.pageSize / 2, reinterpret_cast<char*>(&object.putback));
    original = object;
    RequireGuestFault([&] { destroy(&object); }, "the destructor faults on an unwritable get-first slot that holds the putback address");
    Require(SameBytes(object, original), "nothing is restored when the get-first slot cannot be written");
    for (char** const slot : {static_cast<char**>(nullptr), reinterpret_cast<char**>(pages.ReadOnly())}) {
        makeRestorable();
        object.getNextSlot = slot;
        expected = object;
        expected.getFirst = text;
        RequireGuestFault([&] { destroy(&object); }, "the destructor faults on a null or unwritable get-next slot during the restore");
        Require(SameBytes(object, expected), "the get-first slot is restored before the get-next slot faults");
        makeRestorable();
        object.getEndSlot = slot;
        expected = object;
        expected.getFirst = text;
        expected.getNext = text;
        RequireGuestFault([&] { destroy(&object); }, "the destructor faults on a null or unwritable get-end slot during the restore");
        Require(SameBytes(object, expected), "the get-first and get-next slots are restored before the get-end slot faults");
    }

    FaultyFacets codecvts(pages, 9);
    for (const FaultyFacets::Case& faulty : codecvts.Cases()) {
        ResetProbes();
        MakeIdle(object);
        object.file = &kept.stream;
        object.closeFile = 1;
        object.codecvt = faulty.object;
        object.wroteSome = 1;
        original = object;
        RequireGuestFault([&] { destroy(&object); }, "ending the write, the destructor faults on a codecvt with ", faulty.fault);
        Require(calls.empty() && SameBytes(object, original), "a codecvt fault leaves the destroyed object unchanged");
    }
    ResetProbes();
    MakeIdle(object);
    object.file = &kept.stream;
    object.closeFile = 1;
    object.codecvt = &convertingFacet;
    object.wroteSome = 1;
    unshiftSteps = {{0, "x", -1}};
    unshiftClearsFile = true;
    expected = object;
    expected.wroteSome = 0;
    expected.file = nullptr;
    RequireGuestFault([&] { destroy(&object); }, "the destructor faults when do_unshift left output and cleared the FILE pointer");
    Require(SameBytes(object, expected), "the output fault follows the cleared pending flag and nothing else");

    Filebuf* const fixed = reinterpret_cast<Filebuf*>(pages.ReadOnly() - sizeof(void*));
    ResetProbes();
    MakeIdle(object);
    object.closeFile = 1;
    pages.Store(reinterpret_cast<unsigned char*>(fixed), object);
    RequireGuestFault([&] { destroy(fixed); }, "with the close flag at 1 the destructor faults on an object it cannot write after its vtable pointer");
    Require(SameBytes(*fixed, object) && calls.empty(), "the unwritable object is left unchanged");
    ResetProbes();
    MakeIdle(object);
    object.getFirstSlot = &fixed->getFirst;
    object.file = &kept.stream;
    object.closeFile = 1;
    object.codecvt = &convertingFacet;
    object.wroteSome = 1;
    unshiftSteps = {{0, "x", -1}};
    pages.Store(reinterpret_cast<unsigned char*>(fixed), object);
    RequireGuestFault([&] { destroy(fixed); }, "the destructor faults when it cannot clear the pending flag after unshift reported ok");
    Require(SameBytes(*fixed, object) && calls == std::vector<std::string>({"unshift"}),
        "the pending flag fault follows do_unshift and leaves the object unchanged");

    MakeIdle(object);
    object.locale = pages.Guard();
    RequireGuestFault([&] { destroy(&object); }, "the destructor faults on an unreadable locale object");
    FaultyFacets implementations(pages, 3);
    for (const FaultyFacets::Case& faulty : implementations.Cases()) {
        ResetProbes();
        GuestLocale::Facet* held = faulty.object;
        MakeIdle(object);
        object.locale = &held;
        RequireGuestFault([&] { destroy(&object); }, "the destructor faults on a locale implementation with ", faulty.fault);
        Require(calls.empty() && freed.empty(), "a locale implementation fault releases and frees nothing");
    }
    FaultyFacets released(pages, 1);
    for (const FaultyFacets::Case& faulty : released.Cases()) {
        ResetProbes();
        GuestLocale::Facet* held = &implementation;
        MakeIdle(object);
        object.locale = &held;
        releaseResult = faulty.object;
        RequireGuestFault([&] { destroy(&object); }, "the destructor faults on a released implementation with ", faulty.fault);
        Require(calls == std::vector<std::string>({"release"}) && freed.empty(),
            "a fault on what the release returned follows the release and frees nothing");
    }
    Require(freed.empty() && kept.stream.IsOpen() && kept.Contents().empty(),
        "the faulting destructor calls freed, wrote and closed nothing");
}

void CheckDeletingDestructor() {
    ResetProbes();
    auto* const object = static_cast<Filebuf*>(std::malloc(sizeof(Filebuf)));
    MakeIdle(*object);
    auto* const locale = static_cast<GuestLocale::Facet**>(std::malloc(sizeof(GuestLocale::Facet*)));
    *locale = &implementation;
    object->locale = locale;
    _ZNSt13basic_filebufIwSt11char_traitsIwEED0Ev_nid_postfix(object);
    Require(calls == std::vector<std::string>({"release"}) && freed == std::vector<void*>({locale, object}),
        "the deleting destructor runs the destructor, then frees the object");

    ResetProbes();
    Filebuf kept;
    MakeIdle(kept);
    GuestLocale::Facet* keptImplementation = &implementation;
    kept.locale = &keptImplementation;
    releaseResult = &otherImplementation;
    deleteRaises = Raise::GuestException;
    Require(ThrowsGuestException([&] { _ZNSt13basic_filebufIwSt11char_traitsIwEED0Ev_nid_postfix(&kept); }) && freed.empty(),
        "the deleting destructor frees nothing when the destructor throws");

    ResetProbes();
    WatchedFile file;
    MakeIdle(kept);
    kept.file = &file.stream;
    kept.closeFile = 1;
    kept.codecvt = &convertingFacet;
    kept.wroteSome = 1;
    unshiftSteps = {{1, "abc", -1}};
    unshiftLeavesNext = true;
    bool rejected = false;
    try {
        _ZNSt13basic_filebufIwSt11char_traitsIwEED0Ev_nid_postfix(&kept);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    Require(rejected && freed.empty() && file.stream.IsOpen(),
        "the deleting destructor frees and closes nothing when the unshift output end is rejected");

    ResetProbes();
    RequireGuestFault([] { _ZNSt13basic_filebufIwSt11char_traitsIwEED0Ev_nid_postfix(nullptr); },
        "the deleting destructor faults on a null object");
    Require(freed.empty(), "the faulting deleting destructor frees nothing");
}

void APS5_VABI ExitFromTerminate() {
    if (!unwoundFromProbe) {
        std::fputs("filebuf wide: terminate ran while the throwing callback was still on the stack\n", stderr);
        std::fflush(stderr);
        std::_Exit(1);
    }
    std::puts("filebuf wide: the guest terminate handler ran after the throwing callback was unwound");
    std::fflush(stdout);
    std::_Exit(0);
}

int CheckTerminate(bool fromRelease, Raise raised) {
    _ZSt13set_terminatePFvvE_nid_postfix(ExitFromTerminate);
    ResetProbes();
    WatchedFile file;
    Filebuf object;
    MakeIdle(object);
    GuestLocale::Facet* ownImplementation = &implementation;
    if (fromRelease) {
        object.locale = &ownImplementation;
        releaseRaises = raised;
    } else {
        object.file = &file.stream;
        object.closeFile = 1;
        object.codecvt = &convertingFacet;
        object.wroteSome = 1;
        unshiftRaises = raised;
    }
    try {
        _ZNSt13basic_filebufIwSt11char_traitsIwEED2Ev_nid_postfix(&object);
    } catch (...) {
        std::fputs("filebuf wide: the exception left the destructor\n", stderr);
        return 1;
    }
    std::fputs("filebuf wide: the destructor returned although its callback threw\n", stderr);
    return 1;
}

}

int main(int argc, char** argv) {
    const std::array<void*, 10> api{
        reinterpret_cast<void*>(&TestAllocate), reinterpret_cast<void*>(&TestFree),
        reinterpret_cast<void*>(&TestCalloc), reinterpret_cast<void*>(&TestReallocate),
        reinterpret_cast<void*>(&TestAlign), reinterpret_cast<void*>(&TestRealign),
        reinterpret_cast<void*>(&TestPosixAlign), nullptr, nullptr, nullptr};
    ApplicationHeapRegister_nid_no_patch(api.data());

    streamVtable[4] = reinterpret_cast<std::uintptr_t>(&OverflowProbe);
    streamVtable[5] = reinterpret_cast<std::uintptr_t>(&PbackfailProbe);
    streamVtable[8] = reinterpret_cast<std::uintptr_t>(&UflowProbe);
    facetVtable[4] = reinterpret_cast<std::uintptr_t>(&AlwaysNoconvProbe);
    facetVtable[9] = reinterpret_cast<std::uintptr_t>(&UnshiftProbe);

    if (argc == 2 && std::strcmp(argv[1], "--terminate-unshift") == 0) return CheckTerminate(false, Raise::GuestException);
    if (argc == 2 && std::strcmp(argv[1], "--terminate-release") == 0) return CheckTerminate(true, Raise::GuestException);
    if (argc == 2 && std::strcmp(argv[1], "--terminate-missing") == 0) return CheckTerminate(false, Raise::NotImplemented);

    const GuardedPages pages;
    CheckUnderflow(pages);
    CheckEndwriteEntry();
    CheckEndwriteLoop();
    CheckEndwriteRejectsAndFaults(pages);
    CheckDestructor(_ZNSt13basic_filebufIwSt11char_traitsIwEED2Ev_nid_postfix, pages);
    CheckDestructor(_ZNSt13basic_filebufIwSt11char_traitsIwEED1Ev_nid_postfix, pages);
    CheckDeletingDestructor();
    std::puts("filebuf wide: underflow, _Endwrite and destructor checks passed");
    return 0;
}
