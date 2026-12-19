#include "prx/libSceIcu/CharacterIteratorObject.hpp"
#include "prx/libSceIcu/ClassIds.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/Normalization.hpp"
#include "prx/libSceIcu/Normalizer2Accessors.hpp"
#include "prx/libSceIcu/NormalizerObject.hpp"
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <stdexcept>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

constexpr std::int32_t Success = 0;
constexpr std::size_t NormalizerSize = 120;
constexpr std::size_t ClassIdSlot = 2;
constexpr std::size_t DeletingDestructorSlot = 1;

constexpr std::size_t FilteredOffset = 8;
constexpr std::size_t Norm2Offset = 16;
constexpr std::size_t ModeOffset = 24;
constexpr std::size_t OptionsOffset = 28;
constexpr std::size_t TextOffset = 32;
constexpr std::size_t CurrentIndexOffset = 40;
constexpr std::size_t NextIndexOffset = 44;
constexpr std::size_t BufferOffset = 48;
constexpr std::size_t BufferFlagsOffset = BufferOffset + 8;
constexpr std::size_t BufferStackOffset = BufferOffset + 10;
constexpr std::size_t BufferLengthOffset = BufferOffset + 12;
constexpr std::size_t BufferCapacityOffset = BufferOffset + 16;
constexpr std::size_t BufferArrayOffset = BufferOffset + 24;
constexpr std::size_t BufferPosOffset = 112;

constexpr std::int32_t ModeNone = 1;
constexpr std::int32_t ModeNfd = 2;
constexpr std::int32_t ModeNfc = 4;
constexpr std::int32_t ModeNfkc = 5;
constexpr std::int32_t Unicode32 = 0x20;

constexpr std::int16_t IsBogus = 1;
constexpr std::int16_t ShortString = 2;
constexpr std::int16_t LongString = 4;
constexpr std::int16_t ReadonlyAlias = 8;
constexpr std::int16_t LengthIsLarge = static_cast<std::int16_t>(0xffe0);

using Slot = const void*;
using Destructor = void (APS5_VABI*)(void*);
using ClassId = void* (APS5_VABI*)(const void*);

void Expect(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "normalizer object test failed: %s\n", what);
    std::abort();
}

void ExpectInt(std::int64_t actual, std::int64_t expected, const char* what) {
    if (actual == expected) return;
    std::fprintf(stderr, "normalizer object test failed: %s is %lld, expected %lld\n", what, static_cast<long long>(actual),
                 static_cast<long long>(expected));
    std::abort();
}

template <typename TCall>
bool Rejects(TCall call) {
    try {
        call();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

std::atomic<int> liveAllocations{0};
bool failAllocations = false;
int allocationsBeforeFailure = -1;

void (*onAllocation)(void*) = nullptr;
void* onAllocationContext = nullptr;

void* APS5_VABI HostAllocate(const void*, std::size_t size) {
    if (failAllocations || allocationsBeforeFailure == 0) return nullptr;
    if (allocationsBeforeFailure > 0) --allocationsBeforeFailure;
    if (onAllocation) {
        const auto hook = onAllocation;
        onAllocation = nullptr;
        hook(onAllocationContext);
    }
    ++liveAllocations;
    return std::malloc(size);
}

void* APS5_VABI HostReallocate(const void*, void* memory, std::size_t size) {
    return std::realloc(memory, size);
}

void APS5_VABI HostRelease(const void*, void* memory) {
    if (memory) --liveAllocations;
    std::free(memory);
}

template <typename T>
T Read(const void* object, std::size_t offset) {
    T value{};
    std::memcpy(&value, static_cast<const unsigned char*>(object) + offset, sizeof(value));
    return value;
}

template <typename T>
void Write(void* object, std::size_t offset, T value) {
    std::memcpy(static_cast<unsigned char*>(object) + offset, &value, sizeof(value));
}

struct alignas(8) Memory {
    unsigned char bytes[160];

    Memory() {
        std::memset(bytes, 0xa5, sizeof(bytes));
    }

    void* get() {
        return bytes;
    }

    const void* get() const {
        return bytes;
    }

    bool CanaryIntact() const {
        for (std::size_t i = NormalizerSize; i < sizeof(bytes); ++i)
            if (bytes[i] != 0xa5) return false;
        return true;
    }
};

const Slot* Vtable(const void* object) {
    return Read<const Slot*>(object, 0);
}

template <typename TFunction>
TFunction SlotAt(const void* object, std::size_t index) {
    return reinterpret_cast<TFunction>(const_cast<void*>(Vtable(object)[index]));
}

const Icu::Normalizer2* Instance(std::int32_t mode) {
    std::int32_t status = Success;
    const auto* instance = _ZN6icu_6818Normalizer2Factory11getInstanceE18UNormalizationModeR10UErrorCode_nid_postfix(mode, &status);
    Expect(status == Success && instance != nullptr, "Normalizer2Factory::getInstance");
    return instance;
}

const Icu::Normalizer2* Noop() {
    std::int32_t status = Success;
    const auto* instance = _ZN6icu_6818Normalizer2Factory15getNoopInstanceER10UErrorCode_nid_postfix(&status);
    Expect(status == Success && instance != nullptr, "Normalizer2Factory::getNoopInstance");
    return instance;
}

const Icu::Normalizer2* Norm2(const void* normalizer) {
    return Read<const Icu::Normalizer2*>(normalizer, Norm2Offset);
}

const void* Filtered(const void* normalizer) {
    return Read<const void*>(normalizer, FilteredOffset);
}

void* Text(const void* normalizer) {
    return Read<void*>(normalizer, TextOffset);
}

void ExpectText(const void* iterator, std::int32_t textLength, std::int32_t pos, std::int32_t begin, std::int32_t end, const char* what) {
    Expect(iterator != nullptr, what);
    std::int32_t fields[4]{};
    std::memcpy(fields, static_cast<const unsigned char*>(iterator) + 8, sizeof(fields));
    if (fields[0] == textLength && fields[1] == pos && fields[2] == begin && fields[3] == end) return;
    std::fprintf(stderr, "normalizer object test failed: %s has textLength %d, pos %d, begin %d, end %d; expected %d, %d, %d, %d\n", what, fields[0],
                 fields[1], fields[2], fields[3], textLength, pos, begin, end);
    std::abort();
}

std::int32_t Normalize(const Icu::Normalizer2* normalizer, const char16_t* source, char16_t* destination) {
    std::int32_t status = Success;
    const std::int32_t length = unorm2_normalize_nid_postfix(normalizer, source, -1, destination, 16, &status);
    Expect(status == Success, "unorm2_normalize");
    return length;
}

void SetShortBuffer(void* normalizer, const char16_t* units, std::int32_t length) {
    Write<std::int16_t>(normalizer, BufferFlagsOffset, static_cast<std::int16_t>(ShortString | (length << 5)));
    std::memcpy(static_cast<unsigned char*>(normalizer) + BufferStackOffset, units, static_cast<std::size_t>(length) * sizeof(char16_t));
}

char16_t* SetSharedBuffer(void* normalizer, std::int32_t length, char16_t first) {
    std::size_t bytes = sizeof(std::int32_t) + (static_cast<std::size_t>(length) + 1) * sizeof(char16_t);
    bytes = (bytes + 15) & ~std::size_t{15};
    auto* memory = static_cast<std::int32_t*>(uprv_malloc_nid_postfix(bytes));
    Expect(memory != nullptr, "uprv_malloc for a shared buffer");
    *memory = 1;
    auto* array = reinterpret_cast<char16_t*>(memory + 1);
    for (std::int32_t i = 0; i < length; ++i) array[i] = static_cast<char16_t>(first + i % 26);
    if (length <= 0x3ff) {
        Write<std::int16_t>(normalizer, BufferFlagsOffset, static_cast<std::int16_t>(LongString | (length << 5)));
    } else {
        Write<std::int16_t>(normalizer, BufferFlagsOffset, static_cast<std::int16_t>(LengthIsLarge | LongString));
        Write<std::int32_t>(normalizer, BufferLengthOffset, length);
    }
    Write<std::int32_t>(normalizer, BufferCapacityOffset, static_cast<std::int32_t>((bytes - sizeof(std::int32_t)) / sizeof(char16_t)));
    Write<char16_t*>(normalizer, BufferArrayOffset, array);
    return array;
}

std::int32_t References(const char16_t* array) {
    std::int32_t count = 0;
    std::memcpy(&count, reinterpret_cast<const unsigned char*>(array) - sizeof(count), sizeof(count));
    return count;
}

void Construction() {
    static const char16_t text[] = u"abcdef";
    const Icu::ConstChar16Ptr pointer{text};
    Memory reference;
    _ZN6icu_6822UCharCharacterIteratorC1ENS_14ConstChar16PtrEi_nid_postfix(reference.get(), &pointer, 6);

    Memory normalizer;
    _ZN6icu_6810NormalizerC1ENS_14ConstChar16PtrEi18UNormalizationMode_nid_postfix(normalizer.get(), &pointer, 6, ModeNfkc);
    Expect(Vtable(normalizer.get()) != nullptr && normalizer.CanaryIntact(), "Normalizer writes its vtable and 120 bytes");
    Expect(SlotAt<ClassId>(normalizer.get(), ClassIdSlot)(normalizer.get()) == _ZN6icu_6810Normalizer16getStaticClassIDEv_nid_postfix(),
           "slot 2 is getDynamicClassID");
    Expect(Filtered(normalizer.get()) == nullptr && Norm2(normalizer.get()) == Instance(ModeNfkc), "init picks the NFKC instance");
    ExpectInt(Read<std::int32_t>(normalizer.get(), ModeOffset), ModeNfkc, "fUMode");
    ExpectInt(Read<std::int32_t>(normalizer.get(), OptionsOffset), 0, "fOptions");
    ExpectInt(Read<std::int32_t>(normalizer.get(), CurrentIndexOffset), 0, "currentIndex");
    ExpectInt(Read<std::int32_t>(normalizer.get(), NextIndexOffset), 0, "nextIndex");
    ExpectInt(Read<std::int16_t>(normalizer.get(), BufferFlagsOffset), ShortString, "buffer starts as an empty short string");
    ExpectInt(Read<std::int32_t>(normalizer.get(), BufferPosOffset), 0, "bufferPos");
    void* iterator = Text(normalizer.get());
    ExpectText(iterator, 6, 0, 0, 6, "the UCharCharacterIterator over the text");
    Expect(Vtable(iterator) == Vtable(reference.get()) && Read<const char16_t*>(iterator, 24) == text, "text is a UCharCharacterIterator");
    ExpectInt(liveAllocations, 1, "the iterator comes from uprv_malloc");
    ExpectInt(_ZNK6icu_6810Normalizer8getUModeEv_nid_postfix(normalizer.get()), ModeNfkc, "getUMode");
    ExpectInt(_ZNK6icu_6810Normalizer9getOptionEi_nid_postfix(normalizer.get(), Unicode32), 0, "getOption");
    ExpectInt(_ZNK6icu_6810Normalizer10startIndexEv_nid_postfix(normalizer.get()), 0, "startIndex");
    ExpectInt(_ZNK6icu_6810Normalizer8endIndexEv_nid_postfix(normalizer.get()), 6, "endIndex");
    ExpectInt(_ZNK6icu_6810Normalizer8getIndexEv_nid_postfix(normalizer.get()), 0, "getIndex");
    _ZN6icu_6810NormalizerD1Ev_nid_postfix(normalizer.get());
    ExpectInt(liveAllocations, 0, "the destructor deletes the iterator");

    Memory measured;
    _ZN6icu_6810NormalizerC2ENS_14ConstChar16PtrEi18UNormalizationMode_nid_postfix(measured.get(), &pointer, -1, ModeNone);
    ExpectText(Text(measured.get()), 6, 0, 0, 6, "a length of -1 measures the text");
    Expect(Norm2(measured.get()) == Noop(), "UNORM_NONE takes the no-op instance");
    _ZN6icu_6810Normalizer7setModeE18UNormalizationMode_nid_postfix(measured.get(), 42);
    ExpectInt(_ZNK6icu_6810Normalizer8getUModeEv_nid_postfix(measured.get()), 42, "setMode stores an unknown mode");
    Expect(Norm2(measured.get()) == Noop(), "an unknown mode takes the no-op instance");
    _ZN6icu_6810Normalizer7setModeE18UNormalizationMode_nid_postfix(measured.get(), ModeNfd);
    Expect(Norm2(measured.get()) == Instance(ModeNfd) && Filtered(measured.get()) == nullptr, "setMode runs init");
    Write<const void*>(measured.get(), Norm2Offset, nullptr);
    _ZN6icu_6810Normalizer4initEv_nid_postfix(measured.get());
    Expect(Norm2(measured.get()) == Instance(ModeNfd), "init restores fNorm2");
    _ZN6icu_6810NormalizerD2Ev_nid_postfix(measured.get());
    ExpectInt(liveAllocations, 0, "the base destructor deletes the iterator");

    failAllocations = true;
    Memory starved;
    _ZN6icu_6810NormalizerC1ENS_14ConstChar16PtrEi18UNormalizationMode_nid_postfix(starved.get(), &pointer, 6, ModeNfc);
    failAllocations = false;
    Expect(Text(starved.get()) == nullptr && Norm2(starved.get()) == Instance(ModeNfc), "a failed iterator allocation leaves text null");
    _ZN6icu_6810NormalizerD1Ev_nid_postfix(starved.get());

    Expect(Rejects([&] { _ZN6icu_6810NormalizerC1ENS_14ConstChar16PtrEi18UNormalizationMode_nid_postfix(nullptr, &pointer, 6, ModeNfc); }),
           "a null Normalizer is rejected");
    ExpectInt(liveAllocations, 0, "a rejected constructor allocates nothing");
}

void FromIterator() {
    static const char16_t text[] = u"abcdef";
    const Icu::ConstChar16Ptr pointer{text};
    Memory iterator;
    _ZN6icu_6822UCharCharacterIteratorC1ENS_14ConstChar16PtrEiiii_nid_postfix(iterator.get(), &pointer, 6, 1, 5, 3);

    Memory normalizer;
    _ZN6icu_6810NormalizerC1ERKNS_17CharacterIteratorE18UNormalizationMode_nid_postfix(normalizer.get(), iterator.get(), ModeNfd);
    void* clone = Text(normalizer.get());
    Expect(clone != nullptr && clone != iterator.get() && Vtable(clone) == Vtable(iterator.get()), "the iterator is cloned");
    ExpectText(clone, 6, 3, 1, 5, "the cloned iterator");
    Expect(Norm2(normalizer.get()) == Instance(ModeNfd) && normalizer.CanaryIntact(), "the iterator constructor runs init");
    ExpectInt(_ZNK6icu_6810Normalizer10startIndexEv_nid_postfix(normalizer.get()), 1, "startIndex is the iterator's begin");
    ExpectInt(_ZNK6icu_6810Normalizer8endIndexEv_nid_postfix(normalizer.get()), 5, "endIndex is the iterator's end");
    ExpectInt(_ZNK6icu_6810Normalizer8getIndexEv_nid_postfix(normalizer.get()), 0, "getIndex starts at nextIndex 0");
    ExpectInt(liveAllocations, 1, "the clone comes from uprv_malloc");
    _ZN6icu_6810NormalizerD2Ev_nid_postfix(normalizer.get());
    ExpectInt(liveAllocations, 0, "the destructor deletes the clone");

    _ZN6icu_6810NormalizerC2ERKNS_17CharacterIteratorE18UNormalizationMode_nid_postfix(normalizer.get(), iterator.get(), ModeNfc);
    ExpectText(Text(normalizer.get()), 6, 3, 1, 5, "the base constructor clones too");
    _ZN6icu_6810NormalizerD1Ev_nid_postfix(normalizer.get());

    failAllocations = true;
    _ZN6icu_6810NormalizerC1ERKNS_17CharacterIteratorE18UNormalizationMode_nid_postfix(normalizer.get(), iterator.get(), ModeNfc);
    failAllocations = false;
    Expect(Text(normalizer.get()) == nullptr, "a failed clone leaves text null");
    _ZN6icu_6810NormalizerD1Ev_nid_postfix(normalizer.get());

    Expect(Rejects([&] { _ZN6icu_6810NormalizerC1ERKNS_17CharacterIteratorE18UNormalizationMode_nid_postfix(normalizer.get(), nullptr, ModeNfc); }),
           "a null iterator is rejected");
    ExpectInt(liveAllocations, 0, "every clone is released");
}

void Options() {
    static const char16_t text[] = u"ab";
    const Icu::ConstChar16Ptr pointer{text};
    static const char16_t tenth[] = u"⅒";
    static const char16_t third[] = u"⅓";
    static const char16_t akara[] = u"ᬆ";
    char16_t output[16]{};

    Memory plain;
    _ZN6icu_6810NormalizerC1ENS_14ConstChar16PtrEi18UNormalizationMode_nid_postfix(plain.get(), &pointer, 2, ModeNfkc);
    ExpectInt(Normalize(Norm2(plain.get()), tenth, output), 4, "NFKC expands U+2152");
    Expect(output[0] == u'1' && output[1] == 0x2044 && output[2] == u'1' && output[3] == u'0', "NFKC of U+2152 is 1/10");

    Memory filtered;
    _ZN6icu_6810NormalizerC1ENS_14ConstChar16PtrEi18UNormalizationMode_nid_postfix(filtered.get(), &pointer, 2, ModeNfkc);
    _ZN6icu_6810Normalizer9setOptionEia_nid_postfix(filtered.get(), Unicode32, 1);
    ExpectInt(Read<std::int32_t>(filtered.get(), OptionsOffset), Unicode32, "setOption sets the bit");
    ExpectInt(_ZNK6icu_6810Normalizer9getOptionEi_nid_postfix(filtered.get(), Unicode32), 1, "getOption sees UNORM_UNICODE_3_2");
    const void* filter = Filtered(filtered.get());
    Expect(filter != nullptr && Norm2(filtered.get()) == filter, "UNORM_UNICODE_3_2 installs a FilteredNormalizer2");
    ExpectInt(Normalize(Norm2(filtered.get()), tenth, output), 1, "the Unicode 3.2 filter skips U+2152");
    ExpectInt(output[0], 0x2152, "U+2152 stays as it is");
    ExpectInt(Normalize(Norm2(filtered.get()), third, output), 3, "the Unicode 3.2 filter keeps U+2153");
    Expect(output[0] == u'1' && output[1] == 0x2044 && output[2] == u'3', "NFKC of U+2153 is 1/3");

    _ZN6icu_6810Normalizer9setOptionEia_nid_postfix(filtered.get(), 0x100, 1);
    ExpectInt(Read<std::int32_t>(filtered.get(), OptionsOffset), Unicode32 | 0x100, "setOption adds to the bits");
    ExpectInt(_ZNK6icu_6810Normalizer9getOptionEi_nid_postfix(filtered.get(), 0x100), 1, "getOption sees the second bit");
    Expect(Norm2(filtered.get()) == Filtered(filtered.get()) && Filtered(filtered.get()) != nullptr, "init replaces the FilteredNormalizer2");

    _ZN6icu_6810Normalizer7setModeE18UNormalizationMode_nid_postfix(filtered.get(), ModeNfd);
    ExpectInt(Normalize(Norm2(filtered.get()), akara, output), 1, "the filtered NFD skips U+1B06");
    ExpectInt(output[0], 0x1b06, "U+1B06 stays as it is");
    ExpectInt(Normalize(Instance(ModeNfd), akara, output), 2, "plain NFD decomposes U+1B06");

    const void* kept = Filtered(filtered.get());
    _ZN6icu_6810Normalizer9setOptionEia_nid_postfix(filtered.get(), Unicode32, 0);
    ExpectInt(Read<std::int32_t>(filtered.get(), OptionsOffset), 0x100, "setOption clears only the bit");
    ExpectInt(_ZNK6icu_6810Normalizer9getOptionEi_nid_postfix(filtered.get(), Unicode32), 0, "getOption sees the cleared bit");
    Expect(Norm2(filtered.get()) == Instance(ModeNfd), "without UNORM_UNICODE_3_2 init takes the plain instance");
    Expect(Filtered(filtered.get()) == kept, "init keeps the old FilteredNormalizer2 until the destructor");
    ExpectInt(Normalize(Norm2(filtered.get()), akara, output), 2, "the plain NFD decomposes U+1B06 again");

    _ZN6icu_6810NormalizerD1Ev_nid_postfix(filtered.get());
    _ZN6icu_6810NormalizerD1Ev_nid_postfix(plain.get());
    ExpectInt(liveAllocations, 0, "the option tests release their iterators");
}

struct Page {
    void* base = nullptr;
    std::size_t size = 4096;

    Page() {
#ifdef _WIN32
        base = VirtualAlloc(nullptr, 2 * size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        Expect(base != nullptr, "two writable pages");
#else
        size = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
        base = mmap(nullptr, 2 * size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Expect(base != MAP_FAILED, "two writable pages");
#endif
    }

    void Protect(std::size_t first, std::size_t count, bool writable) {
        void* start = static_cast<unsigned char*>(base) + first * size;
#ifdef _WIN32
        DWORD previous = 0;
        Expect(VirtualProtect(start, count * size, writable ? PAGE_READWRITE : PAGE_READONLY, &previous) != 0, "VirtualProtect");
#else
        Expect(mprotect(start, count * size, writable ? PROT_READ | PROT_WRITE : PROT_READ) == 0, "mprotect");
#endif
    }

    void Writable(bool writable) {
        Protect(0, 2, writable);
    }

    void SecondWritable(bool writable) {
        Protect(1, 1, writable);
    }

    ~Page() {
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, 2 * size);
#endif
    }
};

void RejectedUpdates() {
    static const char16_t text[] = u"ab";
    const Icu::ConstChar16Ptr pointer{text};
    static const char16_t akara[] = u"ᬆ";
    char16_t output[16]{};

    Page page;
    void* normalizer = page.base;
    _ZN6icu_6810NormalizerC1ENS_14ConstChar16PtrEi18UNormalizationMode_nid_postfix(normalizer, &pointer, 2, ModeNfd);
    _ZN6icu_6810Normalizer9setOptionEia_nid_postfix(normalizer, Unicode32, 1);
    const void* filter = Filtered(normalizer);
    Expect(filter != nullptr && Norm2(normalizer) == filter, "UNORM_UNICODE_3_2 installs a FilteredNormalizer2 on the page");
    page.Writable(false);
    Expect(Rejects([&] { _ZN6icu_6810Normalizer7setModeE18UNormalizationMode_nid_postfix(normalizer, ModeNfkc); }),
           "setMode on a read-only Normalizer throws");
    Expect(Rejects([&] { _ZN6icu_6810Normalizer9setOptionEia_nid_postfix(normalizer, 0x100, 1); }),
           "setOption on a read-only Normalizer throws");
    Expect(Rejects([&] { _ZN6icu_6810Normalizer4initEv_nid_postfix(normalizer); }), "init on a read-only Normalizer throws");
    ExpectInt(Read<std::int32_t>(normalizer, ModeOffset), ModeNfd, "a rejected setMode keeps the mode");
    ExpectInt(Read<std::int32_t>(normalizer, OptionsOffset), Unicode32, "a rejected setOption keeps the options");
    Expect(Filtered(normalizer) == filter && Norm2(normalizer) == filter, "a rejected update keeps the FilteredNormalizer2");
    ExpectInt(Normalize(Norm2(normalizer), akara, output), 1, "the kept filter still skips U+1B06");
    ExpectInt(output[0], 0x1b06, "U+1B06 stays as it is");
    page.Writable(true);
    for (const std::int32_t mode : {ModeNfkc, ModeNfd, ModeNfc, ModeNfkc}) {
        const void* previous = Filtered(normalizer);
        _ZN6icu_6810Normalizer7setModeE18UNormalizationMode_nid_postfix(normalizer, mode);
        Expect(Filtered(normalizer) != nullptr && Filtered(normalizer) != previous && Norm2(normalizer) == Filtered(normalizer),
               "a writable update builds the new filter while the old one is still alive");
    }
    _ZN6icu_6810NormalizerD1Ev_nid_postfix(normalizer);
    ExpectInt(liveAllocations, 0, "the rejected update tests release their iterators");

    void* straddling = static_cast<unsigned char*>(page.base) + page.size - 24;
    _ZN6icu_6810NormalizerC1ENS_14ConstChar16PtrEi18UNormalizationMode_nid_postfix(straddling, &pointer, 2, ModeNfd);
    _ZN6icu_6810Normalizer9setOptionEia_nid_postfix(straddling, Unicode32, 1);
    const void* kept = Filtered(straddling);
    unsigned char head[24];
    std::memcpy(head, straddling, sizeof(head));
    page.SecondWritable(false);
    Expect(Rejects([&] { _ZN6icu_6810Normalizer7setModeE18UNormalizationMode_nid_postfix(straddling, ModeNfkc); }),
           "setMode on a Normalizer that ends on a read-only page throws");
    Expect(Rejects([&] { _ZN6icu_6810Normalizer9setOptionEia_nid_postfix(straddling, 0x100, 1); }),
           "setOption on a Normalizer that ends on a read-only page throws");
    Expect(Rejects([&] { _ZN6icu_6810Normalizer4initEv_nid_postfix(straddling); }), "init on a Normalizer that ends on a read-only page throws");
    Expect(std::memcmp(head, straddling, sizeof(head)) == 0, "a rejected update writes nothing to the writable page");
    Expect(Filtered(straddling) == kept && Norm2(straddling) == kept, "a rejected update keeps the FilteredNormalizer2 of a straddling object");
    ExpectInt(Normalize(Norm2(straddling), akara, output), 1, "the kept filter of a straddling object still skips U+1B06");
    page.SecondWritable(true);
    _ZN6icu_6810NormalizerD1Ev_nid_postfix(straddling);
    ExpectInt(liveAllocations, 0, "the straddling update test releases its iterator");
}

void ProtectPages(void* page) {
    static_cast<Page*>(page)->Writable(false);
}

void RejectedConstruction() {
    static const char16_t text[] = u"abcdef";
    const Icu::ConstChar16Ptr pointer{text};
    const auto fromUChars = &_ZN6icu_6810NormalizerC1ENS_14ConstChar16PtrEi18UNormalizationMode_nid_postfix;
    Page page;

    auto* straddling = static_cast<unsigned char*>(page.base) + page.size - 24;
    std::memset(straddling, 0x5a, 24);
    page.SecondWritable(false);
    Expect(Rejects([&] { fromUChars(straddling, &pointer, 6, ModeNfc); }), "a constructor on a Normalizer that ends on a read-only page throws");
    bool untouched = true;
    for (std::size_t index = 0; index < 24; ++index) untouched = untouched && straddling[index] == 0x5a;
    Expect(untouched, "a rejected constructor writes nothing to the writable page");
    ExpectInt(liveAllocations, 0, "a rejected constructor allocates nothing");
    page.SecondWritable(true);

    void* buffered = static_cast<unsigned char*>(page.base) + page.size - BufferPosOffset;
    fromUChars(buffered, &pointer, 6, ModeNfc);
    SetShortBuffer(buffered, u"xyz", 3);
    Write<std::int32_t>(buffered, CurrentIndexOffset, 2);
    Write<std::int32_t>(buffered, NextIndexOffset, 5);
    Write<std::int32_t>(buffered, BufferPosOffset, 1);
    unsigned char head[BufferPosOffset];
    std::memcpy(head, buffered, sizeof(head));
    page.SecondWritable(false);
    Expect(Rejects([&] { _ZN6icu_6810Normalizer11clearBufferEv_nid_postfix(buffered); }),
           "clearBuffer on a Normalizer whose bufferPos is on a read-only page throws");
    Expect(std::memcmp(head, buffered, sizeof(head)) == 0, "a rejected clearBuffer keeps the buffer");
    ExpectInt(_ZNK6icu_6810Normalizer8getIndexEv_nid_postfix(buffered), 2, "after a rejected clearBuffer getIndex still reads currentIndex");
    page.SecondWritable(true);
    _ZN6icu_6810NormalizerD1Ev_nid_postfix(buffered);
    ExpectInt(liveAllocations, 0, "the clearBuffer test releases its iterator");

    onAllocation = ProtectPages;
    onAllocationContext = &page;
    Expect(Rejects([&] { fromUChars(page.base, &pointer, 6, ModeNfc); }),
           "a constructor whose destination turns read-only during construction throws");
    page.Writable(true);
    Expect(onAllocation == nullptr, "the iterator allocation turned the page read-only");
    ExpectInt(liveAllocations, 0, "a rejected constructor releases its iterator");

    Memory original;
    fromUChars(original.get(), &pointer, 6, ModeNfc);
    char16_t* shared = SetSharedBuffer(original.get(), 30, u'a');
    const int before = liveAllocations;
    onAllocation = ProtectPages;
    onAllocationContext = &page;
    Expect(Rejects([&] { _ZN6icu_6810NormalizerC1ERKS0__nid_postfix(page.base, original.get()); }),
           "a copy whose destination turns read-only during construction throws");
    page.Writable(true);
    Expect(onAllocation == nullptr, "the iterator clone turned the page read-only");
    ExpectInt(References(shared), 1, "a rejected copy drops its buffer reference");
    ExpectInt(liveAllocations, before, "a rejected copy releases its iterator");
    _ZN6icu_6810NormalizerD1Ev_nid_postfix(original.get());
    ExpectInt(liveAllocations, 0, "the rejected construction tests release everything");
}

void CopiesAndEquality() {
    static const char16_t text[] = u"abcdef";
    const Icu::ConstChar16Ptr pointer{text};
    static const char16_t xyz[] = u"xyz";
    using Equals = std::int8_t (APS5_VABI*)(const void*, const void*);
    const Equals equals = _ZNK6icu_6810NormalizereqERKS0__nid_postfix;

    Memory original;
    _ZN6icu_6810NormalizerC1ENS_14ConstChar16PtrEi18UNormalizationMode_nid_postfix(original.get(), &pointer, 6, ModeNfc);
    _ZN6icu_6810Normalizer9setOptionEia_nid_postfix(original.get(), Unicode32, 1);
    Write<std::int32_t>(original.get(), CurrentIndexOffset, 2);
    Write<std::int32_t>(original.get(), NextIndexOffset, 4);
    Write<std::int32_t>(original.get(), BufferPosOffset, 1);
    SetShortBuffer(original.get(), xyz, 3);
    ExpectInt(_ZNK6icu_6810Normalizer8getIndexEv_nid_postfix(original.get()), 2, "getIndex inside the buffer is currentIndex");

    Memory copy;
    _ZN6icu_6810NormalizerC1ERKS0__nid_postfix(copy.get(), original.get());
    Expect(copy.CanaryIntact() && Vtable(copy.get()) == Vtable(original.get()), "the copy constructor installs the same vtable");
    ExpectInt(Read<std::int32_t>(copy.get(), ModeOffset), ModeNfc, "the copy keeps fUMode");
    ExpectInt(Read<std::int32_t>(copy.get(), OptionsOffset), Unicode32, "the copy keeps fOptions");
    Expect(Filtered(copy.get()) != nullptr && Filtered(copy.get()) != Filtered(original.get()) && Norm2(copy.get()) == Filtered(copy.get()),
           "the copy builds its own FilteredNormalizer2");
    Expect(Text(copy.get()) != Text(original.get()), "the copy clones the iterator");
    ExpectText(Text(copy.get()), 6, 0, 0, 6, "the copied iterator");
    ExpectInt(Read<std::int32_t>(copy.get(), CurrentIndexOffset), 2, "the copy keeps currentIndex");
    ExpectInt(Read<std::int32_t>(copy.get(), NextIndexOffset), 4, "the copy keeps nextIndex");
    ExpectInt(Read<std::int32_t>(copy.get(), BufferPosOffset), 1, "the copy keeps bufferPos");
    ExpectInt(Read<std::int16_t>(copy.get(), BufferFlagsOffset), ShortString | (3 << 5), "the copied buffer is a short string");
    Expect(std::memcmp(copy.bytes + BufferStackOffset, xyz, 6) == 0, "the copied buffer has the same code units");

    Expect(equals(original.get(), original.get()) == 1, "a Normalizer equals itself");
    Expect(equals(original.get(), copy.get()) == 1 && equals(copy.get(), original.get()) == 1, "a Normalizer equals its copy");
    Write<std::int32_t>(copy.get(), CurrentIndexOffset, 3);
    Expect(equals(original.get(), copy.get()) == 1, "operator== ignores currentIndex");
    Write<std::int32_t>(copy.get(), NextIndexOffset, 5);
    Expect(equals(original.get(), copy.get()) == 0, "a different nextIndex is unequal");
    Write<std::int32_t>(copy.get(), NextIndexOffset, 4);
    Write<std::int32_t>(copy.get(), BufferPosOffset, 2);
    Expect(equals(original.get(), copy.get()) == 0, "a different bufferPos is unequal");
    Write<std::int32_t>(copy.get(), BufferPosOffset, 1);
    copy.bytes[BufferStackOffset] = 'w';
    Expect(equals(original.get(), copy.get()) == 0, "a different buffer is unequal");
    copy.bytes[BufferStackOffset] = 'x';
    Write<std::int32_t>(Text(copy.get()), 12, 1);
    Expect(equals(original.get(), copy.get()) == 0, "a different iterator position is unequal");
    Write<std::int32_t>(Text(copy.get()), 12, 0);
    _ZN6icu_6810Normalizer9setOptionEia_nid_postfix(copy.get(), 0x100, 1);
    Expect(equals(original.get(), copy.get()) == 0, "different options are unequal");
    _ZN6icu_6810Normalizer9setOptionEia_nid_postfix(copy.get(), 0x100, 0);
    _ZN6icu_6810Normalizer7setModeE18UNormalizationMode_nid_postfix(copy.get(), ModeNfd);
    Expect(equals(original.get(), copy.get()) == 0, "a different mode is unequal");
    _ZN6icu_6810Normalizer7setModeE18UNormalizationMode_nid_postfix(copy.get(), ModeNfc);
    Expect(equals(original.get(), copy.get()) == 1, "restored fields are equal again");

    void* clone = _ZNK6icu_6810Normalizer5cloneEv_nid_postfix(original.get());
    Expect(clone != nullptr && equals(clone, original.get()) == 1, "clone returns an equal Normalizer");
    ExpectInt(Read<std::int32_t>(clone, CurrentIndexOffset), 2, "the clone keeps currentIndex");
    SlotAt<Destructor>(clone, DeletingDestructorSlot)(clone);

    Write<std::int32_t>(original.get(), BufferPosOffset, 3);
    ExpectInt(_ZNK6icu_6810Normalizer8getIndexEv_nid_postfix(original.get()), 4, "getIndex past the buffer is nextIndex");
    _ZN6icu_6810Normalizer11clearBufferEv_nid_postfix(original.get());
    ExpectInt(Read<std::int16_t>(original.get(), BufferFlagsOffset), ShortString, "clearBuffer empties the buffer");
    ExpectInt(Read<std::int32_t>(original.get(), BufferPosOffset), 0, "clearBuffer resets bufferPos");
    ExpectInt(_ZNK6icu_6810Normalizer8getIndexEv_nid_postfix(original.get()), 4, "an empty buffer gives nextIndex");
    Expect(equals(original.get(), copy.get()) == 0, "a cleared buffer differs from the copy");

    _ZN6icu_6810NormalizerD1Ev_nid_postfix(copy.get());
    _ZN6icu_6810NormalizerD1Ev_nid_postfix(original.get());

    _ZN6icu_6810NormalizerC1ENS_14ConstChar16PtrEi18UNormalizationMode_nid_postfix(original.get(), &pointer, 6, ModeNfc);
    failAllocations = true;
    Expect(_ZNK6icu_6810Normalizer5cloneEv_nid_postfix(original.get()) == nullptr, "clone without memory returns null");
    failAllocations = false;
    _ZN6icu_6810NormalizerD1Ev_nid_postfix(original.get());

    Expect(Rejects([] { _ZNK6icu_6810Normalizer5cloneEv_nid_postfix(nullptr); }), "clone of a null Normalizer is rejected");
    Expect(Rejects([&] { equals(copy.get(), nullptr); }), "comparing with a null Normalizer is rejected");
    Expect(Rejects([] { _ZNK6icu_6810Normalizer8getIndexEv_nid_postfix(nullptr); }), "getIndex of a null Normalizer is rejected");
    ExpectInt(liveAllocations, 0, "the copy tests release everything");
}

void ConcurrentReferences() {
    static const char16_t text[] = u"abcdef";
    const Icu::ConstChar16Ptr pointer{text};
    Memory original;
    _ZN6icu_6810NormalizerC1ENS_14ConstChar16PtrEi18UNormalizationMode_nid_postfix(original.get(), &pointer, 6, ModeNfc);
    char16_t* shared = SetSharedBuffer(original.get(), 30, u'a');
    std::atomic<bool> start{false};
    const auto copyAndDestroy = [&] {
        while (!start.load()) {
        }
        for (int round = 0; round < 20000; ++round) {
            Memory copy;
            _ZN6icu_6810NormalizerC1ERKS0__nid_postfix(copy.get(), original.get());
            _ZN6icu_6810NormalizerD1Ev_nid_postfix(copy.get());
        }
    };
    std::thread first(copyAndDestroy);
    std::thread second(copyAndDestroy);
    start = true;
    first.join();
    second.join();
    ExpectInt(References(shared), 1, "concurrent copies and destructions leave one reference");
    _ZN6icu_6810NormalizerD1Ev_nid_postfix(original.get());
    ExpectInt(liveAllocations, 0, "the concurrent copies release everything");
}

void Buffers() {
    static const char16_t text[] = u"abcdef";
    const Icu::ConstChar16Ptr pointer{text};
    const auto equals = _ZNK6icu_6810NormalizereqERKS0__nid_postfix;

    Memory original;
    _ZN6icu_6810NormalizerC1ENS_14ConstChar16PtrEi18UNormalizationMode_nid_postfix(original.get(), &pointer, 6, ModeNfc);
    char16_t* shared = SetSharedBuffer(original.get(), 30, u'a');
    Memory copy;
    _ZN6icu_6810NormalizerC2ERKS0__nid_postfix(copy.get(), original.get());
    ExpectInt(References(shared), 2, "copying a shared buffer adds a reference");
    Expect(Read<char16_t*>(copy.get(), BufferArrayOffset) == shared, "the copy shares the array");
    ExpectInt(Read<std::int16_t>(copy.get(), BufferFlagsOffset), LongString | (30 << 5), "the copy keeps the shared flags");
    ExpectInt(Read<std::int32_t>(copy.get(), BufferCapacityOffset), 38, "the copy keeps the capacity");
    void* clone = _ZNK6icu_6810Normalizer5cloneEv_nid_postfix(copy.get());
    ExpectInt(References(shared), 3, "the clone shares the array too");
    _ZN6icu_6810NormalizerD0Ev_nid_postfix(clone);
    ExpectInt(References(shared), 2, "the deleting destructor drops its reference");
    _ZN6icu_6810NormalizerD1Ev_nid_postfix(copy.get());
    ExpectInt(References(shared), 1, "the destructor drops its reference");
    _ZN6icu_6810Normalizer11clearBufferEv_nid_postfix(original.get());
    ExpectInt(Read<std::int16_t>(original.get(), BufferFlagsOffset), LongString, "clearBuffer keeps the shared storage");
    ExpectInt(References(shared), 1, "clearBuffer keeps the reference");
    Memory emptyCopy;
    _ZN6icu_6810NormalizerC1ERKS0__nid_postfix(emptyCopy.get(), original.get());
    ExpectInt(Read<std::int16_t>(emptyCopy.get(), BufferFlagsOffset), ShortString, "an empty buffer copies as an empty short string");
    ExpectInt(References(shared), 1, "an empty buffer is not shared");
    Expect(equals(original.get(), emptyCopy.get()) == 1, "empty buffers are equal in any storage");
    _ZN6icu_6810NormalizerD1Ev_nid_postfix(emptyCopy.get());
    _ZN6icu_6810NormalizerD1Ev_nid_postfix(original.get());
    ExpectInt(liveAllocations, 0, "the last reference frees the shared array");

    _ZN6icu_6810NormalizerC1ENS_14ConstChar16PtrEi18UNormalizationMode_nid_postfix(original.get(), &pointer, 6, ModeNfc);
    shared = SetSharedBuffer(original.get(), 1100, u'a');
    _ZN6icu_6810NormalizerC1ERKS0__nid_postfix(copy.get(), original.get());
    ExpectInt(Read<std::int16_t>(copy.get(), BufferFlagsOffset), LengthIsLarge | LongString, "a long length keeps the large flag");
    ExpectInt(Read<std::int32_t>(copy.get(), BufferLengthOffset), 1100, "a long length is copied");
    Expect(equals(original.get(), copy.get()) == 1, "long shared buffers are equal");
    shared[1099] = u'#';
    Expect(equals(original.get(), copy.get()) == 1, "both still see the shared array");
    _ZN6icu_6810NormalizerD1Ev_nid_postfix(copy.get());
    _ZN6icu_6810NormalizerD1Ev_nid_postfix(original.get());
    ExpectInt(liveAllocations, 0, "the long shared array is freed");

    static const char16_t hello[] = u"hello";
    _ZN6icu_6810NormalizerC1ENS_14ConstChar16PtrEi18UNormalizationMode_nid_postfix(original.get(), &pointer, 6, ModeNfc);
    Write<std::int16_t>(original.get(), BufferFlagsOffset, static_cast<std::int16_t>(ReadonlyAlias | (5 << 5)));
    Write<const char16_t*>(original.get(), BufferArrayOffset, hello);
    Write<std::int32_t>(original.get(), BufferCapacityOffset, 5);
    _ZN6icu_6810NormalizerC1ERKS0__nid_postfix(copy.get(), original.get());
    ExpectInt(Read<std::int16_t>(copy.get(), BufferFlagsOffset), ShortString | (5 << 5), "a short read-only alias is copied into the stack buffer");
    Expect(std::memcmp(copy.bytes + BufferStackOffset, hello, 10) == 0, "the alias text is copied");
    Expect(equals(original.get(), copy.get()) == 1, "an alias equals its stack copy");
    _ZN6icu_6810NormalizerD1Ev_nid_postfix(copy.get());

    static const char16_t forty[] = u"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMN";
    Write<std::int16_t>(original.get(), BufferFlagsOffset, static_cast<std::int16_t>(ReadonlyAlias | (40 << 5)));
    Write<const char16_t*>(original.get(), BufferArrayOffset, forty);
    Write<std::int32_t>(original.get(), BufferCapacityOffset, 40);
    _ZN6icu_6810NormalizerC1ERKS0__nid_postfix(copy.get(), original.get());
    ExpectInt(Read<std::int16_t>(copy.get(), BufferFlagsOffset), LongString | (40 << 5), "a long read-only alias gets its own array");
    ExpectInt(Read<std::int32_t>(copy.get(), BufferCapacityOffset), 46, "the new array holds 46 code units");
    const char16_t* own = Read<const char16_t*>(copy.get(), BufferArrayOffset);
    Expect(own != forty && References(own) == 1 && std::memcmp(own, forty, 80) == 0, "the new array has the text and one reference");
    Expect(equals(original.get(), copy.get()) == 1, "an alias equals its heap copy");
    _ZN6icu_6810NormalizerD1Ev_nid_postfix(copy.get());

    allocationsBeforeFailure = 1;
    _ZN6icu_6810NormalizerC1ERKS0__nid_postfix(copy.get(), original.get());
    allocationsBeforeFailure = -1;
    ExpectText(Text(copy.get()), 6, 0, 0, 6, "the iterator is cloned before the buffer");
    ExpectInt(Read<std::int16_t>(copy.get(), BufferFlagsOffset), IsBogus, "a failed buffer allocation leaves the copy bogus");
    Expect(Read<const void*>(copy.get(), BufferArrayOffset) == nullptr && Read<std::int32_t>(copy.get(), BufferCapacityOffset) == 0,
           "a bogus copy has no array and no capacity");
    Expect(equals(original.get(), copy.get()) == 0, "a bogus copy differs from the alias");
    _ZN6icu_6810NormalizerD1Ev_nid_postfix(copy.get());

    Memory bogus;
    Write<std::int16_t>(original.get(), BufferFlagsOffset, IsBogus);
    Write<const void*>(original.get(), BufferArrayOffset, nullptr);
    Write<std::int32_t>(original.get(), BufferCapacityOffset, 0);
    _ZN6icu_6810NormalizerC1ERKS0__nid_postfix(bogus.get(), original.get());
    ExpectInt(Read<std::int16_t>(bogus.get(), BufferFlagsOffset), IsBogus, "a bogus buffer copies as bogus");
    Expect(Read<const void*>(bogus.get(), BufferArrayOffset) == nullptr, "a bogus copy has no array");
    Expect(equals(original.get(), bogus.get()) == 1, "bogus buffers are equal");
    _ZN6icu_6810Normalizer11clearBufferEv_nid_postfix(bogus.get());
    ExpectInt(Read<std::int16_t>(bogus.get(), BufferFlagsOffset), ShortString, "clearBuffer turns a bogus buffer into an empty one");
    Expect(equals(original.get(), bogus.get()) == 0, "a bogus buffer differs from an empty one");
    _ZN6icu_6810NormalizerD1Ev_nid_postfix(bogus.get());
    _ZN6icu_6810NormalizerD1Ev_nid_postfix(original.get());
    ExpectInt(liveAllocations, 0, "the buffer tests release everything");
}

}

int main() {
    std::int32_t status = Success;
    u_setMemoryFunctions_nid_postfix(nullptr, HostAllocate, HostReallocate, HostRelease, &status);
    Expect(status == Success, "u_setMemoryFunctions");
    Construction();
    FromIterator();
    Options();
    RejectedUpdates();
    RejectedConstruction();
    CopiesAndEquality();
    Buffers();
    ConcurrentReferences();
    ExpectInt(liveAllocations, 0, "every object from uprv_malloc is released");
    std::puts("guest ICU normalizer object tests passed");
}
