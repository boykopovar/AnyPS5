#include "prx/libSceLibcInternal/include/Api.hpp"
#include "prx/libSceLibcInternal/include/InventoryExports6.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/FileStream.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include "tests/TemporaryFile.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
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
extern std::uint64_t _ZNSt7codecvtIcc9_MbstatetE2idE_nid_postfix;
}

namespace {

static_assert(std::is_same_v<decltype(&_ZNSt13basic_filebufIcSt11char_traitsIcEE9underflowEv_nid_postfix), int (APS5_VABI*)(void*)>);
static_assert(std::is_same_v<decltype(&_ZNSt13basic_filebufIcSt11char_traitsIcEE9_EndwriteEv_nid_postfix), bool (APS5_VABI*)(void*)>);
static_assert(std::is_same_v<decltype(&_ZNSt13basic_filebufIcSt11char_traitsIcEE5imbueERKSt6locale_nid_postfix),
    void (APS5_VABI*)(void*, const GuestLocale::Implementation* const*)>);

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
    const void* locale;
    char* savedGetFirst;
    char* savedGetEnd;
    const void* codecvt;
    char putback;
    unsigned char wroteSome;
    std::array<unsigned char, 6> reserved;
    std::uint64_t state[2];
    unsigned char closeFile;
    std::array<unsigned char, 7> reservedFile;
    FileStream* file;
    std::array<std::byte, 32> suffix;
};

static_assert(offsetof(Filebuf, getNextSlot) == 0x38);
static_assert(offsetof(Filebuf, getEndSlot) == 0x58);
static_assert(offsetof(Filebuf, codecvt) == 0x80);
static_assert(offsetof(Filebuf, wroteSome) == 0x89);
static_assert(offsetof(Filebuf, state) == 0x90);
static_assert(offsetof(Filebuf, file) == 0xa8);
static_assert(std::has_unique_object_representations_v<Filebuf>);

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "filebuf narrow: %s\n", message);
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

enum class ThreadRole { None, Locale, Imbue, Race };

constexpr unsigned RaceThreads = 8;
constexpr std::chrono::seconds MeetingDeadline{5};
std::atomic<unsigned> heapAllocations{0};
std::atomic<unsigned> heapFrees{0};
std::atomic<void*> lastFacetAllocation{nullptr};
std::mutex heapMutex;
std::condition_variable heapChanged;
std::vector<void*> liveFacets;
std::vector<void*> freedFacets;
unsigned facetAllocations = 0;
unsigned facetDoubleFrees = 0;
bool localeThreadAllocating = false;
bool imbueThreadAllocating = false;
unsigned orderMeetings = 0;
unsigned raceThreadsAllocating = 0;
unsigned raceMeetings = 0;
unsigned threadsFinished = 0;
thread_local ThreadRole threadRole = ThreadRole::None;
thread_local bool threadMet = false;

void MeetOtherThreadsInAllocator(std::unique_lock<std::mutex>& lock) {
    if (threadRole == ThreadRole::None || threadMet) return;
    threadMet = true;
    if (threadRole == ThreadRole::Race) {
        ++raceThreadsAllocating;
        heapChanged.notify_all();
        if (heapChanged.wait_for(lock, MeetingDeadline, [] { return raceThreadsAllocating == RaceThreads; })) ++raceMeetings;
        return;
    }
    bool& own = threadRole == ThreadRole::Locale ? localeThreadAllocating : imbueThreadAllocating;
    const bool& other = threadRole == ThreadRole::Locale ? imbueThreadAllocating : localeThreadAllocating;
    own = true;
    heapChanged.notify_all();
    if (heapChanged.wait_for(lock, MeetingDeadline, [&] { return other; })) ++orderMeetings;
}

void* APS5_VABI TestAllocate(std::size_t size) {
    void* const pointer = std::malloc(size);
    ++heapAllocations;
    std::unique_lock lock(heapMutex);
    std::erase(freedFacets, pointer);
    if (size == sizeof(GuestLocale::Facet)) {
        lastFacetAllocation = pointer;
        ++facetAllocations;
        liveFacets.push_back(pointer);
    }
    MeetOtherThreadsInAllocator(lock);
    return pointer;
}

void APS5_VABI TestFree(void* pointer) {
    if (!pointer) return;
    {
        const std::lock_guard lock(heapMutex);
        if (std::erase(liveFacets, pointer) != 0) {
            freedFacets.push_back(pointer);
        } else if (std::find(freedFacets.begin(), freedFacets.end(), pointer) != freedFacets.end()) {
            ++facetDoubleFrees;
            return;
        }
    }
    ++heapFrees;
    std::free(pointer);
}

void* Reused(void* pointer) {
    const std::lock_guard lock(heapMutex);
    std::erase(freedFacets, pointer);
    return pointer;
}

void* APS5_VABI TestCalloc(std::size_t count, std::size_t size) { return Reused(std::calloc(count, size)); }
void* APS5_VABI TestReallocate(void* pointer, std::size_t size) { return Reused(std::realloc(pointer, size)); }
void* APS5_VABI TestAlign(std::size_t, std::size_t size) { return Reused(std::malloc(size)); }
void* APS5_VABI TestRealign(void* pointer, std::size_t size, std::size_t) { return Reused(std::realloc(pointer, size)); }
int APS5_VABI TestPosixAlign(void** pointer, std::size_t, std::size_t size) {
    *pointer = Reused(std::malloc(size));
    return *pointer ? 0 : 12;
}

struct UnshiftStep {
    int alwaysNoconv;
    int result;
    const char* output;
    int wroteSome;
};

std::vector<std::string> calls;
int uflowResult = 0;
int overflowResult = 0;
const void* overflowCodecvt = nullptr;
bool overflowReplacesCodecvt = false;
int facetAlwaysNoconv = 0;
std::vector<UnshiftStep> unshiftSteps;
std::size_t unshiftPosition = 0;
std::vector<std::size_t> unshiftCapacities;
const void* unshiftState = nullptr;
bool unshiftLeavesNext = false;
unsigned localeRetains = 0;
unsigned localeReleases = 0;
unsigned localeHoldsAtAlwaysNoconv = 0;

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
    localeHoldsAtAlwaysNoconv = localeRetains - localeReleases;
    if (unshiftPosition < unshiftSteps.size()) return unshiftSteps[unshiftPosition].alwaysNoconv;
    return facetAlwaysNoconv;
}

int APS5_VABI UnshiftProbe(void*, std::uint64_t* state, char* first, char* last, char** next) {
    calls.emplace_back("unshift");
    Require(unshiftPosition < unshiftSteps.size(), "unshift is called only while the script has steps");
    const UnshiftStep step = unshiftSteps[unshiftPosition++];
    unshiftState = state;
    unshiftCapacities.push_back(static_cast<std::size_t>(last - first));
    const std::size_t length = std::strlen(step.output);
    Require(length <= static_cast<std::size_t>(last - first), "scripted unshift output fits the buffer");
    std::memcpy(first, step.output, length);
    if (!unshiftLeavesNext) *next = first + length;
    if (step.wroteSome >= 0) {
        auto* self = reinterpret_cast<Filebuf*>(reinterpret_cast<unsigned char*>(state) - offsetof(Filebuf, state));
        self->wroteSome = static_cast<unsigned char>(step.wroteSome);
    }
    return step.result;
}

std::array<std::uintptr_t, 16> streamVtable{};
std::array<std::uintptr_t, 11> facetVtable{};
GuestLocale::Facet convertingFacet{reinterpret_cast<const GuestLocale::FacetVtable*>(facetVtable.data()), 1, 0};
GuestLocale::Facet otherFacet{reinterpret_cast<const GuestLocale::FacetVtable*>(facetVtable.data()), 1, 0};

void ResetProbes() {
    calls.clear();
    uflowResult = 0;
    overflowResult = 0;
    overflowCodecvt = nullptr;
    overflowReplacesCodecvt = false;
    facetAlwaysNoconv = 0;
    unshiftSteps.clear();
    unshiftPosition = 0;
    unshiftCapacities.clear();
    unshiftState = nullptr;
    unshiftLeavesNext = false;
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

void CheckUnderflowReadsBufferedCharacter() {
    char text[] = {'a', static_cast<char>(0xff), 'c'};
    ResetProbes();
    Filebuf object = MakeObject();
    SetGetArea(object, text + 1, text + 3);
    const Filebuf original = object;
    errno = 31;
    Require(_ZNSt13basic_filebufIcSt11char_traitsIcEE9underflowEv_nid_postfix(&object) == 0xff,
        "underflow returns the buffered character as an unsigned value");
    Require(errno == 31 && calls.empty() && SameBytes(object, original),
        "underflow on buffered input calls no virtual and leaves the object and errno unchanged");

    char* externalNext = text;
    char* externalEnd = text + 1;
    object.getNextSlot = &externalNext;
    object.getEndSlot = &externalEnd;
    object.getNext = nullptr;
    object.getEnd = nullptr;
    Require(_ZNSt13basic_filebufIcSt11char_traitsIcEE9underflowEv_nid_postfix(&object) == 'a' && externalNext == text,
        "underflow reads through the get-area slots without advancing");
}

void CheckUnderflowRefills() {
    char text[] = "xy";
    struct Area { char* next; char* end; };
    const Area areas[] = {{nullptr, nullptr}, {nullptr, text + 2}, {text + 1, text + 1}, {text + 2, text + 1}, {text, nullptr}};
    for (const Area& area : areas) {
        ResetProbes();
        Filebuf object = MakeObject();
        SetGetArea(object, area.next, area.end);
        const Filebuf original = object;
        uflowResult = 0x1c8;
        Require(_ZNSt13basic_filebufIcSt11char_traitsIcEE9underflowEv_nid_postfix(&object) == 0x1c8,
            "underflow returns what uflow returned");
        Require(calls == std::vector<std::string>({"uflow", "pbackfail 456"}),
            "underflow on an exhausted get area calls uflow, then pbackfail with its result");
        Require(SameBytes(object, original), "underflow itself leaves the object unchanged when refilling");
    }

    ResetProbes();
    Filebuf object = MakeObject();
    SetGetArea(object, nullptr, nullptr);
    uflowResult = -1;
    Require(_ZNSt13basic_filebufIcSt11char_traitsIcEE9underflowEv_nid_postfix(&object) == -1 &&
        calls == std::vector<std::string>({"uflow"}), "underflow returns eof without pbackfail when uflow fails");
}

struct GuardedPages {
    unsigned char* base = nullptr;
    std::size_t pageSize = 4096;

    GuardedPages() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize ? static_cast<std::size_t>(info.dwPageSize) : 4096;
        base = static_cast<unsigned char*>(VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(base != nullptr, "VirtualAlloc guarded pages");
        DWORD previous = 0;
        Require(VirtualProtect(base, pageSize, PAGE_READONLY, &previous) != 0, "VirtualProtect read-only");
        Require(VirtualProtect(base + pageSize, pageSize, PAGE_NOACCESS, &previous) != 0, "VirtualProtect guard");
#else
        const long size = sysconf(_SC_PAGESIZE);
        pageSize = size > 0 ? static_cast<std::size_t>(size) : 4096;
        void* mapped = mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED, "mmap guarded pages");
        base = static_cast<unsigned char*>(mapped);
        Require(mprotect(base, pageSize, PROT_READ) == 0, "mprotect read-only");
        Require(mprotect(base + pageSize, pageSize, PROT_NONE) == 0, "mprotect guard");
#endif
    }

    GuardedPages(const GuardedPages&) = delete;
    GuardedPages& operator=(const GuardedPages&) = delete;

    ~GuardedPages() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, pageSize * 2);
#endif
    }

    unsigned char* ReadOnly() const { return base; }
    unsigned char* Guard() const { return base + pageSize; }
};

void CheckUnderflowFaults(const GuardedPages& pages) {
    char text[] = "z";
    ResetProbes();
    uflowResult = 'q';
    RequireGuestFault([] { _ZNSt13basic_filebufIcSt11char_traitsIcEE9underflowEv_nid_postfix(nullptr); },
        "underflow faults on a null object");
    RequireGuestFault([&] { _ZNSt13basic_filebufIcSt11char_traitsIcEE9underflowEv_nid_postfix(pages.Guard()); },
        "underflow faults on an unreadable object");

    Filebuf object = MakeObject();
    SetGetArea(object, text, text + 1);
    object.getNextSlot = nullptr;
    RequireGuestFault([&] { _ZNSt13basic_filebufIcSt11char_traitsIcEE9underflowEv_nid_postfix(&object); },
        "underflow faults on a null next slot");
    SetGetArea(object, text, text + 1);
    object.getEndSlot = nullptr;
    RequireGuestFault([&] { _ZNSt13basic_filebufIcSt11char_traitsIcEE9underflowEv_nid_postfix(&object); },
        "underflow faults on a null end slot");
    SetGetArea(object, reinterpret_cast<char*>(pages.Guard()), reinterpret_cast<char*>(pages.Guard()) + 1);
    RequireGuestFault([&] { _ZNSt13basic_filebufIcSt11char_traitsIcEE9underflowEv_nid_postfix(&object); },
        "underflow faults on an unreadable get pointer");

    SetGetArea(object, nullptr, nullptr);
    object.vtable = nullptr;
    RequireGuestFault([&] { _ZNSt13basic_filebufIcSt11char_traitsIcEE9underflowEv_nid_postfix(&object); },
        "underflow faults on a null vtable");
    std::array<std::uintptr_t, 16> slots{};
    object.vtable = slots.data();
    RequireGuestFault([&] { _ZNSt13basic_filebufIcSt11char_traitsIcEE9underflowEv_nid_postfix(&object); },
        "underflow faults on a null uflow");
    slots[8] = reinterpret_cast<std::uintptr_t>(pages.ReadOnly());
    RequireGuestFault([&] { _ZNSt13basic_filebufIcSt11char_traitsIcEE9underflowEv_nid_postfix(&object); },
        "underflow faults on a non-executable uflow");
    slots[8] = reinterpret_cast<std::uintptr_t>(&UflowProbe);
    RequireGuestFault([&] { _ZNSt13basic_filebufIcSt11char_traitsIcEE9underflowEv_nid_postfix(&object); },
        "underflow faults on a null pbackfail after uflow succeeded");
}

std::string ReadWholeFile(FileStream& stream) {
    Require(fflush_nid_postfix(&stream) == 0, "flushed the stream before reading it back");
    std::array<char, 256> bytes{};
#ifdef _WIN32
    const int descriptor = ::_fileno(stream.GetHandle());
    Require(::_lseeki64(descriptor, 0, SEEK_SET) == 0, "rewound the stream descriptor");
    const long count = ::_read(descriptor, bytes.data(), static_cast<unsigned>(bytes.size()));
#else
    const long count = static_cast<long>(::pread(::fileno(stream.GetHandle()), bytes.data(), bytes.size(), 0));
#endif
    Require(count >= 0, "read the stream descriptor back");
    return std::string(bytes.data(), static_cast<std::size_t>(count));
}

std::FILE* OpenReadOnly() {
#ifdef _WIN32
    return std::fopen("NUL", "rb");
#else
    return std::fopen("/dev/null", "rb");
#endif
}

Filebuf MakeWriter(FileStream* file) {
    Filebuf object = MakeObject();
    object.codecvt = &convertingFacet;
    object.wroteSome = 1;
    object.file = file;
    return object;
}

void CheckEndwriteWithoutPendingShift() {
    ResetProbes();
    Filebuf object = MakeObject();
    object.codecvt = nullptr;
    object.wroteSome = 1;
    Filebuf original = object;
    errno = 44;
    Require(_ZNSt13basic_filebufIcSt11char_traitsIcEE9_EndwriteEv_nid_postfix(&object) && calls.empty() &&
        SameBytes(object, original) && errno == 44, "_Endwrite without a codecvt succeeds without any call");

    object.codecvt = &convertingFacet;
    object.wroteSome = 0;
    original = object;
    Require(_ZNSt13basic_filebufIcSt11char_traitsIcEE9_EndwriteEv_nid_postfix(&object) && calls.empty() &&
        SameBytes(object, original), "_Endwrite with nothing written succeeds without any call");
}

void CheckEndwriteOverflowAndNoconv() {
    FileStream stream(TemporaryFile::Open());
    ResetProbes();
    Filebuf object = MakeWriter(&stream);
    Filebuf original = object;
    overflowResult = -1;
    Require(!_ZNSt13basic_filebufIcSt11char_traitsIcEE9_EndwriteEv_nid_postfix(&object) &&
        calls == std::vector<std::string>({"overflow -1"}) && SameBytes(object, original),
        "_Endwrite fails without touching the codecvt when overflow(eof) fails");

    ResetProbes();
    facetAlwaysNoconv = 0x102;
    Require(_ZNSt13basic_filebufIcSt11char_traitsIcEE9_EndwriteEv_nid_postfix(&object) &&
        calls == std::vector<std::string>({"overflow -1", "always_noconv"}) && SameBytes(object, original),
        "_Endwrite succeeds without unshift when the codecvt never converts");

    ResetProbes();
    GuestLocale::Facet classic{};
    _ZNSt7codecvtIcc9_MbstatetEC2Em_nid_postfix(&classic, 1);
    object.codecvt = &classic;
    original = object;
    Require(_ZNSt13basic_filebufIcSt11char_traitsIcEE9_EndwriteEv_nid_postfix(&object) &&
        calls == std::vector<std::string>({"overflow -1"}) && SameBytes(object, original),
        "_Endwrite with the library's codecvt<char, char> writes nothing and keeps the pending flag");
    Require(ReadWholeFile(stream).empty(), "_Endwrite wrote nothing without a shift sequence");
}

void CheckEndwriteWritesShiftSequence() {
    FileStream stream(TemporaryFile::Open());
    ResetProbes();
    Filebuf object = MakeWriter(&stream);
    Filebuf expected = object;
    expected.wroteSome = 0;
    unshiftSteps = {{0, 0, "end", -1}};
    Require(_ZNSt13basic_filebufIcSt11char_traitsIcEE9_EndwriteEv_nid_postfix(&object),
        "_Endwrite succeeds when unshift completes");
    Require(calls == std::vector<std::string>({"overflow -1", "always_noconv", "unshift"}),
        "_Endwrite flushes with overflow(eof), asks always_noconv, then unshifts once");
    Require(unshiftState == object.state && unshiftCapacities == std::vector<std::size_t>({8}),
        "unshift receives the filebuf conversion state and an 8-byte buffer");
    Require(SameBytes(object, expected), "a completed unshift clears only the pending flag");
    Require(ReadWholeFile(stream) == "end", "_Endwrite writes the shift sequence to the file");

    for (const unsigned char flag : {2, 0xff}) {
        ResetProbes();
        object = MakeWriter(&stream);
        object.wroteSome = flag;
        unshiftSteps = {{0, 0, "", -1}};
        Require(_ZNSt13basic_filebufIcSt11char_traitsIcEE9_EndwriteEv_nid_postfix(&object) && object.wroteSome == 0 &&
            calls == std::vector<std::string>({"overflow -1", "always_noconv", "unshift"}),
            "_Endwrite starts for any pending flag that is not zero");
    }
}

void CheckEndwritePartialSteps() {
    FileStream stream(TemporaryFile::Open());
    ResetProbes();
    Filebuf object = MakeWriter(&stream);
    unshiftSteps = {{0, 1, "12345678", -1}, {0, 1, "", -1}, {0, 1, "abcdefghijklmnop", -1}, {0, 1, "", -1}, {0, 0, "Z", -1}};
    Require(_ZNSt13basic_filebufIcSt11char_traitsIcEE9_EndwriteEv_nid_postfix(&object) && object.wroteSome == 0,
        "_Endwrite repeats unshift while it reports partial");
    Require(unshiftCapacities == std::vector<std::size_t>({8, 8, 16, 16, 24}),
        "the unshift buffer grows by 8 bytes only after a partial step without output");
    Require(calls.size() == 11 && calls[9] == "always_noconv" && calls[10] == "unshift",
        "always_noconv is asked before every unshift");
    Require(ReadWholeFile(stream) == "12345678abcdefghijklmnopZ", "every partial output reaches the file in order");

    FileStream cleared(TemporaryFile::Open());
    ResetProbes();
    object = MakeWriter(&cleared);
    unshiftSteps = {{0, 1, "ab", 0}, {0, 0, "never", -1}};
    Require(_ZNSt13basic_filebufIcSt11char_traitsIcEE9_EndwriteEv_nid_postfix(&object) && unshiftPosition == 1,
        "_Endwrite stops after a partial step once the pending flag is clear");
    Require(ReadWholeFile(cleared) == "ab", "the output of that partial step was written");

    ResetProbes();
    object = MakeWriter(&cleared);
    unshiftSteps = {{0, 1, "", 0}};
    Require(_ZNSt13basic_filebufIcSt11char_traitsIcEE9_EndwriteEv_nid_postfix(&object) && unshiftPosition == 1,
        "_Endwrite stops after an empty partial step once the pending flag is clear");

    ResetProbes();
    object = MakeWriter(&cleared);
    unshiftSteps = {{0, 0, "cd", 7}, {1, 0, "never", -1}};
    Require(_ZNSt13basic_filebufIcSt11char_traitsIcEE9_EndwriteEv_nid_postfix(&object) && unshiftPosition == 1 &&
        object.wroteSome == 0, "a completed unshift clears the pending flag after the facet returned");
    Require(ReadWholeFile(cleared) == "abcd", "the completed output was appended");
}

void CheckEndwriteResults() {
    FileStream stream(TemporaryFile::Open());
    ResetProbes();
    Filebuf object = MakeWriter(&stream);
    Filebuf original = object;
    unshiftSteps = {{0, 3, "ignored", -1}};
    Require(_ZNSt13basic_filebufIcSt11char_traitsIcEE9_EndwriteEv_nid_postfix(&object) && SameBytes(object, original),
        "_Endwrite succeeds and keeps the pending flag when unshift reports noconv");
    for (const int result : {2, 4, -1}) {
        ResetProbes();
        unshiftSteps = {{0, result, "ignored", -1}};
        Require(!_ZNSt13basic_filebufIcSt11char_traitsIcEE9_EndwriteEv_nid_postfix(&object) && SameBytes(object, original),
            "_Endwrite fails when unshift reports an error");
    }
    Require(ReadWholeFile(stream).empty(), "noconv and error results write nothing");

    ResetProbes();
    GuestLocale::Facet stale{nullptr, 1, 0};
    object.codecvt = &stale;
    original = object;
    overflowReplacesCodecvt = true;
    overflowCodecvt = &convertingFacet;
    facetAlwaysNoconv = 1;
    Filebuf replaced = original;
    replaced.codecvt = &convertingFacet;
    Require(_ZNSt13basic_filebufIcSt11char_traitsIcEE9_EndwriteEv_nid_postfix(&object) && SameBytes(object, replaced),
        "_Endwrite reads the codecvt again after overflow");

    FileStream readOnly(OpenReadOnly());
    ResetProbes();
    object = MakeWriter(&readOnly);
    unshiftSteps = {{0, 1, "lost", -1}, {0, 0, "never", -1}};
    Require(!_ZNSt13basic_filebufIcSt11char_traitsIcEE9_EndwriteEv_nid_postfix(&object) && unshiftPosition == 1 &&
        object.wroteSome == 1, "_Endwrite fails when the file does not take the whole output");
    ResetProbes();
    unshiftSteps = {{0, 0, "lost", -1}};
    Require(!_ZNSt13basic_filebufIcSt11char_traitsIcEE9_EndwriteEv_nid_postfix(&object) && object.wroteSome == 0,
        "a failed write after a completed unshift still clears the pending flag");
}

void CheckEndwriteRejectsAndFaults(const GuardedPages& pages) {
    FileStream stream(TemporaryFile::Open());
    ResetProbes();
    Filebuf object = MakeWriter(&stream);
    unshiftSteps = {{0, 1, "abc", -1}};
    unshiftLeavesNext = true;
    bool rejected = false;
    try {
        _ZNSt13basic_filebufIcSt11char_traitsIcEE9_EndwriteEv_nid_postfix(&object);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    Require(rejected && ReadWholeFile(stream).empty(), "_Endwrite throws when unshift leaves its output end outside the buffer");

    RequireGuestFault([] { _ZNSt13basic_filebufIcSt11char_traitsIcEE9_EndwriteEv_nid_postfix(nullptr); },
        "_Endwrite faults on a null object");
    RequireGuestFault([&] { _ZNSt13basic_filebufIcSt11char_traitsIcEE9_EndwriteEv_nid_postfix(pages.Guard() - offsetof(Filebuf, codecvt)); },
        "_Endwrite faults on an object whose codecvt pointer is unreadable");

    ResetProbes();
    object = MakeWriter(nullptr);
    unshiftSteps = {{0, 0, "x", -1}};
    RequireGuestFault([&] { _ZNSt13basic_filebufIcSt11char_traitsIcEE9_EndwriteEv_nid_postfix(&object); },
        "_Endwrite faults when output is pending for a null FILE");
    ResetProbes();
    object = MakeWriter(nullptr);
    unshiftSteps = {{0, 0, "", -1}};
    Require(_ZNSt13basic_filebufIcSt11char_traitsIcEE9_EndwriteEv_nid_postfix(&object),
        "_Endwrite does not read the FILE when unshift produced nothing");

    ResetProbes();
    object = MakeWriter(&stream);
    object.vtable = nullptr;
    RequireGuestFault([&] { _ZNSt13basic_filebufIcSt11char_traitsIcEE9_EndwriteEv_nid_postfix(&object); },
        "_Endwrite faults on a null vtable");
    std::array<std::uintptr_t, 16> slots{};
    slots[4] = reinterpret_cast<std::uintptr_t>(pages.ReadOnly());
    object.vtable = slots.data();
    RequireGuestFault([&] { _ZNSt13basic_filebufIcSt11char_traitsIcEE9_EndwriteEv_nid_postfix(&object); },
        "_Endwrite faults on a non-executable overflow");

    ResetProbes();
    object = MakeWriter(&stream);
    overflowReplacesCodecvt = true;
    RequireGuestFault([&] { _ZNSt13basic_filebufIcSt11char_traitsIcEE9_EndwriteEv_nid_postfix(&object); },
        "_Endwrite faults when overflow cleared the codecvt");

    ResetProbes();
    GuestLocale::Facet broken{nullptr, 1, 0};
    object = MakeWriter(&stream);
    object.codecvt = &broken;
    RequireGuestFault([&] { _ZNSt13basic_filebufIcSt11char_traitsIcEE9_EndwriteEv_nid_postfix(&object); },
        "_Endwrite faults on a codecvt without a vtable");
    std::array<std::uintptr_t, 11> facetSlots{};
    facetSlots[4] = reinterpret_cast<std::uintptr_t>(&AlwaysNoconvProbe);
    broken.vtable = reinterpret_cast<const GuestLocale::FacetVtable*>(facetSlots.data());
    RequireGuestFault([&] { _ZNSt13basic_filebufIcSt11char_traitsIcEE9_EndwriteEv_nid_postfix(&object); },
        "_Endwrite faults on a null unshift");
    Require(ReadWholeFile(stream).empty(), "the faulting calls wrote nothing");
}

void APS5_VABI LocaleDestroyProbe(GuestLocale::Facet*) {}

void APS5_VABI LocaleRetainProbe(GuestLocale::Facet*) {
    ++localeRetains;
}

GuestLocale::Facet* APS5_VABI LocaleReleaseProbe(GuestLocale::Facet*) {
    ++localeReleases;
    return nullptr;
}

const GuestLocale::FacetVtable localeVtable{LocaleDestroyProbe, LocaleDestroyProbe, LocaleRetainProbe, LocaleReleaseProbe};

struct TestLocale {
    std::array<GuestLocale::Facet*, 64> table{};
    GuestLocale::Implementation implementation{};
    const GuestLocale::Implementation* handle = &implementation;

    TestLocale(std::uint64_t count, bool transparent, const char* name) {
        implementation.base.vtable = &localeVtable;
        implementation.facets = table.data();
        implementation.facetCount = count;
        implementation.transparent = transparent;
        implementation.name = name;
    }

    TestLocale(const TestLocale&) = delete;
    TestLocale& operator=(const TestLocale&) = delete;
};

class GlobalLocale {
public:
    explicit GlobalLocale(GuestLocale::Implementation* locale) : previous(_ZNSt6locale16_GetgloballocaleEv_nid_postfix()) {
        LocaleSetGlobal_nid_no_patch(locale);
    }
    GlobalLocale(const GlobalLocale&) = delete;
    GlobalLocale& operator=(const GlobalLocale&) = delete;
    ~GlobalLocale() { LocaleSetGlobal_nid_no_patch(previous); }

private:
    GuestLocale::Implementation* previous;
};

bool ThrowsBadLocaleName(Filebuf& object, const TestLocale& locale) {
    try {
        _ZNSt13basic_filebufIcSt11char_traitsIcEE5imbueERKSt6locale_nid_postfix(&object, &locale.handle);
    } catch (const std::runtime_error& error) {
        using GuestWhat = const char* (APS5_VABI*)(const void*);
        const auto* table = *reinterpret_cast<const void* const* const*>(&error);
        if (std::strcmp(static_cast<const LibcException::TypeRecord*>(table[-1])->name, "St13runtime_error") != 0) return false;
        return std::strcmp(std::bit_cast<GuestWhat>(table[2])(&error), "bad locale name") == 0;
    }
    return false;
}

Filebuf ResetObject(const Filebuf& before, Filebuf* address) {
    Filebuf expected = before;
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
    return expected;
}

void CheckImbue(const GuardedPages& pages) {
    ResetProbes();
    Filebuf object = MakeObject();
    const Filebuf original = object;
    for (const char* name : {"X", "CX", "en_US", static_cast<const char*>(nullptr)}) {
        TestLocale unnamed(0, false, name);
        const unsigned live = heapAllocations - heapFrees;
        lastFacetAllocation = nullptr;
        Require(ThrowsBadLocaleName(object, unnamed) && SameBytes(object, original) && calls.empty(),
            "imbue throws runtime_error for a locale without codecvt whose name is not C or empty");
        Require(lastFacetAllocation.load() != nullptr && heapAllocations - heapFrees == live,
            "imbue frees the facet it allocated when the locale name is rejected");
    }
    const std::uint64_t index = _ZNSt7codecvtIcc9_MbstatetE2idE_nid_postfix;
    Require(index != 0 && index < 63, "imbue assigned the codecvt<char, char> facet index");

    TestLocale converting(index + 1, false, "X");
    converting.table[index] = &convertingFacet;
    Filebuf expected = ResetObject(original, &object);
    expected.codecvt = &convertingFacet;
    errno = 52;
    _ZNSt13basic_filebufIcSt11char_traitsIcEE5imbueERKSt6locale_nid_postfix(&object, &converting.handle);
    Require(SameBytes(object, expected) && calls == std::vector<std::string>({"always_noconv"}) && errno == 52,
        "imbue with a converting codecvt stores it and resets the six buffer pointers to the object's own fields");
    Require(convertingFacet.references == 1, "imbue does not retain the locale's facet");

    ResetProbes();
    facetAlwaysNoconv = 0x100;
    object = original;
    _ZNSt13basic_filebufIcSt11char_traitsIcEE5imbueERKSt6locale_nid_postfix(&object, &converting.handle);
    Require(SameBytes(object, expected), "imbue reads only the low byte of always_noconv");

    ResetProbes();
    facetAlwaysNoconv = 1;
    object = original;
    expected = original;
    expected.codecvt = nullptr;
    _ZNSt13basic_filebufIcSt11char_traitsIcEE5imbueERKSt6locale_nid_postfix(&object, &converting.handle);
    Require(SameBytes(object, expected), "imbue with a codecvt that never converts only clears the stored codecvt");

    ResetProbes();
    TestLocale global(index + 1, false, "X");
    global.table[index] = &otherFacet;
    {
        const GlobalLocale installed(&global.implementation);
        TestLocale transparent(index + 1, true, "X");
        object = original;
        expected = ResetObject(original, &object);
        expected.codecvt = &otherFacet;
        localeRetains = 0;
        localeReleases = 0;
        _ZNSt13basic_filebufIcSt11char_traitsIcEE5imbueERKSt6locale_nid_postfix(&object, &transparent.handle);
        Require(SameBytes(object, expected), "imbue falls back to the global locale for a transparent locale");
        Require(localeRetains == 1 && localeReleases == 1 && localeHoldsAtAlwaysNoconv == 1,
            "imbue holds the global locale until it has asked the facet, then releases it once");

        TestLocale opaque(index, false, "X");
        object = original;
        Require(ThrowsBadLocaleName(object, opaque) && SameBytes(object, original),
            "imbue ignores the global locale for a locale that is not transparent");

        TestLocale preferred(index + 1, true, "X");
        preferred.table[index] = &convertingFacet;
        expected.codecvt = &convertingFacet;
        _ZNSt13basic_filebufIcSt11char_traitsIcEE5imbueERKSt6locale_nid_postfix(&object, &preferred.handle);
        Require(SameBytes(object, expected), "imbue prefers the locale's own facet over the global one");
        Require(localeRetains == 1 && localeReleases == 1, "imbue leaves the global locale alone when it is not consulted");

        global.implementation.facets = nullptr;
        RequireGuestFault([&] { _ZNSt13basic_filebufIcSt11char_traitsIcEE5imbueERKSt6locale_nid_postfix(&object, &transparent.handle); },
            "imbue faults on a global locale whose facet table is null");
        Require(localeRetains == 2 && localeReleases == 2, "imbue releases the global locale when the lookup faults");
    }

    ResetProbes();
    TestLocale bare(index + 1, false, "X");
    {
        const GlobalLocale installed(&bare.implementation);
        TestLocale transparent(0, true, "X");
        object = original;
        localeRetains = 0;
        localeReleases = 0;
        Require(ThrowsBadLocaleName(object, transparent) && SameBytes(object, original),
            "imbue throws for a rejected name after the global locale had no facet either");
        Require(localeRetains == 1 && localeReleases == 1, "imbue releases the global locale when bad locale name is thrown");
    }
    {
        const GlobalLocale cleared(nullptr);
        TestLocale transparent(0, true, "C");
        object = original;
        RequireGuestFault([&] { _ZNSt13basic_filebufIcSt11char_traitsIcEE5imbueERKSt6locale_nid_postfix(&object, &transparent.handle); },
            "imbue faults on a transparent locale without the facet when the global locale is cleared");
        Require(_ZNSt6locale16_GetgloballocaleEv_nid_postfix() == nullptr && SameBytes(object, original),
            "the faulting imbue leaves the global locale cleared and the object unchanged");
    }

    {
        const GlobalLocale unreadable(reinterpret_cast<GuestLocale::Implementation*>(pages.Guard()));
        TestLocale transparent(0, true, "C");
        RequireGuestFault([&] { _ZNSt13basic_filebufIcSt11char_traitsIcEE5imbueERKSt6locale_nid_postfix(&object, &transparent.handle); },
            "imbue faults on a transparent locale without the facet when the global locale is unreadable");
    }
    const auto notExecutable = reinterpret_cast<void (APS5_VABI*)(GuestLocale::Facet*)>(pages.ReadOnly());
    const GuestLocale::FacetVtable unusableVtables[] = {
        {LocaleDestroyProbe, LocaleDestroyProbe, nullptr, LocaleReleaseProbe},
        {LocaleDestroyProbe, LocaleDestroyProbe, LocaleRetainProbe, nullptr},
        {LocaleDestroyProbe, nullptr, LocaleRetainProbe, LocaleReleaseProbe},
        {LocaleDestroyProbe, LocaleDestroyProbe, notExecutable, LocaleReleaseProbe}};
    TestLocale unusable(index + 1, false, "X");
    unusable.table[index] = &otherFacet;
    {
        const GlobalLocale installed(&unusable.implementation);
        TestLocale transparent(0, true, "C");
        localeRetains = 0;
        localeReleases = 0;
        for (std::size_t choice = 0; choice <= std::size(unusableVtables); ++choice) {
            unusable.implementation.base.vtable = choice == 0 ? nullptr : &unusableVtables[choice - 1];
            object = original;
            RequireGuestFault([&] { _ZNSt13basic_filebufIcSt11char_traitsIcEE5imbueERKSt6locale_nid_postfix(&object, &transparent.handle); },
                "imbue faults before holding a global locale whose reference methods are not callable");
            Require(SameBytes(object, original) && localeRetains == 0 && localeReleases == 0,
                "imbue neither holds nor reads a global locale it cannot hold");
        }
    }

    ResetProbes();
    TestLocale classic(0, false, "C");
    object = original;
    expected = original;
    expected.codecvt = nullptr;
    unsigned allocations = heapAllocations;
    lastFacetAllocation = nullptr;
    _ZNSt13basic_filebufIcSt11char_traitsIcEE5imbueERKSt6locale_nid_postfix(&object, &classic.handle);
    Require(SameBytes(object, expected) && calls.empty(),
        "imbue with the C locale creates the default codecvt, which never converts");
    auto* const created = static_cast<GuestLocale::Facet*>(lastFacetAllocation.load());
    Require(created != nullptr && heapAllocations == allocations + 1, "creating the default codecvt allocates one facet");
    Require(created->references == 1 &&
        created->vtable == reinterpret_cast<const GuestLocale::FacetVtable*>(&_ZTVSt7codecvtIcc9_MbstatetE_nid_postfix[2]),
        "the default codecvt<char, char> ends with exactly one reference");
    bool alreadyRegistered = false;
    try {
        _ZNSt6locale5facet9_RegisterEv_nid_postfix(created);
    } catch (const std::runtime_error&) {
        alreadyRegistered = true;
    }
    Require(alreadyRegistered, "the default codecvt is registered with the locale facets");

    allocations = heapAllocations;
    for (const char* name : {"X", "C"}) {
        TestLocale later(0, false, name);
        object = original;
        _ZNSt13basic_filebufIcSt11char_traitsIcEE5imbueERKSt6locale_nid_postfix(&object, &later.handle);
        Require(SameBytes(object, expected), "imbue reuses the default codecvt without reading the locale name again");
    }
    Require(heapAllocations == allocations && created->references == 1,
        "reusing the default codecvt allocates nothing and adds no reference");

    ResetProbes();
    RequireGuestFault([&] { _ZNSt13basic_filebufIcSt11char_traitsIcEE5imbueERKSt6locale_nid_postfix(&object, nullptr); },
        "imbue faults on a null locale");
    const GuestLocale::Implementation* nullImplementation = nullptr;
    RequireGuestFault([&] { _ZNSt13basic_filebufIcSt11char_traitsIcEE5imbueERKSt6locale_nid_postfix(&object, &nullImplementation); },
        "imbue faults on a locale without an implementation");
    TestLocale tableless(index + 1, false, "C");
    tableless.implementation.facets = nullptr;
    RequireGuestFault([&] { _ZNSt13basic_filebufIcSt11char_traitsIcEE5imbueERKSt6locale_nid_postfix(&object, &tableless.handle); },
        "imbue faults on a null facet table");
    for (const int alwaysNoconv : {0, 1}) {
        facetAlwaysNoconv = alwaysNoconv;
        RequireGuestFault([&] { _ZNSt13basic_filebufIcSt11char_traitsIcEE5imbueERKSt6locale_nid_postfix(nullptr, &converting.handle); },
            "imbue faults on a null object");
        RequireGuestFault([&] { _ZNSt13basic_filebufIcSt11char_traitsIcEE5imbueERKSt6locale_nid_postfix(pages.ReadOnly(), &converting.handle); },
            "imbue faults on a read-only object");
    }
    GuestLocale::Facet broken{nullptr, 1, 0};
    converting.table[index] = &broken;
    RequireGuestFault([&] { _ZNSt13basic_filebufIcSt11char_traitsIcEE5imbueERKSt6locale_nid_postfix(&object, &converting.handle); },
        "imbue faults on a codecvt without a vtable");
}

void FinishThread() {
    const std::lock_guard lock(heapMutex);
    ++threadsFinished;
    heapChanged.notify_all();
}

bool CheckLockOrder() {
    Filebuf object = MakeObject();
    Filebuf expected = object;
    expected.codecvt = nullptr;
    TestLocale classic(0, false, "C");
    GuestLocale::Implementation* sceV2Global = nullptr;
    std::thread localeThread([&] {
        threadRole = ThreadRole::Locale;
        sceV2Global = _ZNSt8__sce_v26locale16_GetgloballocaleEv_nid_postfix();
        FinishThread();
    });
    std::thread imbueThread([&] {
        threadRole = ThreadRole::Imbue;
        _ZNSt13basic_filebufIcSt11char_traitsIcEE5imbueERKSt6locale_nid_postfix(&object, &classic.handle);
        FinishThread();
    });
    bool met = false;
    {
        std::unique_lock lock(heapMutex);
        if (!heapChanged.wait_for(lock, MeetingDeadline * 3, [] { return threadsFinished == 2; })) {
            std::fprintf(stderr, "filebuf narrow: imbue and the first sce_v2 locale use block each other\n");
            std::_Exit(1);
        }
        met = orderMeetings == 2;
    }
    localeThread.join();
    imbueThread.join();
    Require(sceV2Global != nullptr && SameBytes(object, expected), "both calls completed with their results");
    return met;
}

void CheckCreationRace() {
    std::array<Filebuf, RaceThreads> objects;
    Filebuf expected = MakeObject();
    expected.codecvt = nullptr;
    TestLocale classic(0, false, "C");
    std::atomic<unsigned> failures{0};
    std::vector<std::thread> threads;
    for (Filebuf& object : objects) {
        object = MakeObject();
        threads.emplace_back([&] {
            threadRole = ThreadRole::Race;
            try {
                _ZNSt13basic_filebufIcSt11char_traitsIcEE5imbueERKSt6locale_nid_postfix(&object, &classic.handle);
            } catch (...) {
                ++failures;
            }
            FinishThread();
        });
    }
    {
        std::unique_lock lock(heapMutex);
        if (!heapChanged.wait_for(lock, MeetingDeadline * 3, [] { return threadsFinished == RaceThreads; })) {
            std::fprintf(stderr, "filebuf narrow: threads creating the default codecvt together did not finish\n");
            std::_Exit(1);
        }
    }
    for (std::thread& thread : threads) thread.join();
    Require(failures == 0, "no thread failed while the default codecvt was created");
    for (const Filebuf& object : objects)
        Require(SameBytes(object, expected), "every thread stored a null codecvt");
    GuestLocale::Facet* saved = nullptr;
    {
        const std::lock_guard lock(heapMutex);
        Require(facetDoubleFrees == 0, "no facet was freed twice");
        Require(facetAllocations >= 1 && liveFacets.size() == 1, "exactly one default codecvt stays allocated");
        saved = static_cast<GuestLocale::Facet*>(liveFacets.front());
        std::printf("filebuf narrow: %u threads, %u facets allocated, %u threads allocated together\n",
            RaceThreads, facetAllocations, raceMeetings);
    }
    Require(saved->references == 1, "the surviving default codecvt has exactly one reference");
    bool alreadyRegistered = false;
    try {
        _ZNSt6locale5facet9_RegisterEv_nid_postfix(saved);
    } catch (const std::runtime_error&) {
        alreadyRegistered = true;
    }
    Require(alreadyRegistered, "the surviving default codecvt is registered");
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

    if (argc == 2 && std::strcmp(argv[1], "--lock-order") == 0) {
        if (!CheckLockOrder()) {
            std::puts("filebuf narrow: the threads did not meet, lock order not exercised");
            return 77;
        }
        std::puts("filebuf narrow: lock order check passed");
        return 0;
    }
    if (argc == 2 && std::strcmp(argv[1], "--creation-race") == 0) {
        CheckCreationRace();
        std::puts("filebuf narrow: default codecvt creation race check passed");
        return 0;
    }

    const GuardedPages pages;
    CheckUnderflowReadsBufferedCharacter();
    CheckUnderflowRefills();
    CheckUnderflowFaults(pages);
    CheckEndwriteWithoutPendingShift();
    CheckEndwriteOverflowAndNoconv();
    CheckEndwriteWritesShiftSequence();
    CheckEndwritePartialSteps();
    CheckEndwriteResults();
    CheckEndwriteRejectsAndFaults(pages);
    CheckImbue(pages);
    std::puts("filebuf narrow: underflow, _Endwrite and imbue checks passed");
    return 0;
}
