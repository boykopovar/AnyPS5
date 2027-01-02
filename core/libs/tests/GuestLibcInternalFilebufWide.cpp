#include "prx/libSceLibcInternal/include/Api.hpp"
#include "prx/libSceLibcInternal/include/CodecvtWide.hpp"
#include "prx/libSceLibcInternal/include/InventoryExports.hpp"
#include "prx/libSceLibcInternal/include/InventoryExports6.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/FileStream.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include "tests/TemporaryFile.hpp"
#include <algorithm>
#include <array>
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
#include <io.h>
#else
#include <unistd.h>
#endif

#define WIDE(member) _ZNSt13basic_filebufIwSt11char_traitsIwEE##member##_nid_postfix
#define NARROW(member) _ZNSt13basic_filebufIcSt11char_traitsIcEE##member##_nid_postfix

namespace {

using Destructor = void (APS5_VABI*)(void*);

static_assert(std::is_same_v<decltype(&WIDE(8overflowEi)), int (APS5_VABI*)(void*, int)>);
static_assert(std::is_same_v<decltype(&WIDE(9pbackfailEi)), int (APS5_VABI*)(void*, int)>);
static_assert(std::is_same_v<decltype(&WIDE(9underflowEv)), int (APS5_VABI*)(void*)>);
static_assert(std::is_same_v<decltype(&WIDE(9_EndwriteEv)), bool (APS5_VABI*)(void*)>);
static_assert(std::is_same_v<decltype(&WIDE(D0Ev)), Destructor>);
static_assert(std::is_same_v<decltype(&NARROW(D0Ev)), Destructor>);

struct WideFilebuf {
    const void* vtable;
    std::uint16_t* getFirst;
    std::uint16_t* putFirst;
    std::uint16_t** getFirstSlot;
    std::uint16_t** putFirstSlot;
    std::uint16_t* getNext;
    std::uint16_t* putNext;
    std::uint16_t** getNextSlot;
    std::uint16_t** putNextSlot;
    std::uint16_t* getEnd;
    std::uint16_t* putEnd;
    std::uint16_t** getEndSlot;
    std::uint16_t** putEndSlot;
    const void* const* locale;
    std::uint16_t* savedGetFirst;
    std::uint16_t* savedGetEnd;
    const void* codecvt;
    std::uint16_t putback;
    unsigned char wroteSome;
    std::array<unsigned char, 5> reserved;
    std::uint64_t state[2];
    unsigned char closeFile;
    std::array<unsigned char, 7> reservedFile;
    FileStream* file;
    std::array<std::byte, 32> suffix;
};

static_assert(offsetof(WideFilebuf, getFirstSlot) == 0x18);
static_assert(offsetof(WideFilebuf, getNextSlot) == 0x38);
static_assert(offsetof(WideFilebuf, putNextSlot) == 0x40);
static_assert(offsetof(WideFilebuf, getEndSlot) == 0x58);
static_assert(offsetof(WideFilebuf, putEndSlot) == 0x60);
static_assert(offsetof(WideFilebuf, locale) == 0x68);
static_assert(offsetof(WideFilebuf, savedGetFirst) == 0x70);
static_assert(offsetof(WideFilebuf, codecvt) == 0x80);
static_assert(offsetof(WideFilebuf, putback) == 0x88);
static_assert(offsetof(WideFilebuf, wroteSome) == 0x8a);
static_assert(offsetof(WideFilebuf, state) == 0x90);
static_assert(offsetof(WideFilebuf, closeFile) == 0xa0);
static_assert(offsetof(WideFilebuf, file) == 0xa8);
static_assert(std::has_unique_object_representations_v<WideFilebuf>);

constexpr std::size_t NarrowWroteSomeOffset = 0x89;
constexpr int Eof = -1;
constexpr int Ok = 0;
constexpr int Partial = 1;
constexpr int Error = 2;
constexpr int Noconv = 3;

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

struct ConversionStep {
    int result;
    const char* output;
    bool consumed;
};

std::vector<std::string> calls;
std::vector<void*> freed;
int uflowResult = 0;
int overflowResult = 0;
ConversionStep convertStep{};
std::vector<ConversionStep> unshiftSteps;
std::size_t unshiftPosition = 0;
std::uint16_t convertedElement = 0;
const void* convertState = nullptr;
bool outputOutsideBuffer = false;
GuestLocale::Facet* releaseResult = nullptr;

void* APS5_VABI TestAllocate(std::size_t size) { return std::malloc(size); }
void APS5_VABI TestFree(void* pointer) {
    if (pointer) freed.push_back(pointer);
}
void* APS5_VABI TestCalloc(std::size_t count, std::size_t size) { return std::calloc(count, size); }
void* APS5_VABI TestReallocate(void* pointer, std::size_t size) { return std::realloc(pointer, size); }
void* APS5_VABI TestAlign(std::size_t, std::size_t size) { return std::malloc(size); }
void* APS5_VABI TestRealign(void* pointer, std::size_t size, std::size_t) { return std::realloc(pointer, size); }
int APS5_VABI TestPosixAlign(void** pointer, std::size_t, std::size_t size) {
    *pointer = std::malloc(size);
    return *pointer ? 0 : 12;
}

int APS5_VABI OverflowProbe(void*, int character) {
    calls.emplace_back("overflow " + std::to_string(character));
    return overflowResult;
}

int APS5_VABI PbackfailProbe(void*, int character) {
    calls.emplace_back("pbackfail " + std::to_string(character));
    return Eof;
}

int APS5_VABI UflowProbe(void*) {
    calls.emplace_back("uflow");
    return uflowResult;
}

bool APS5_VABI AlwaysNoconvProbe(const void*) {
    calls.emplace_back("always_noconv");
    return false;
}

int APS5_VABI ConvertProbe(void*, std::uint64_t* state, const std::uint16_t* first1, const std::uint16_t* last1,
    const std::uint16_t** next1, char* first2, char* last2, char** next2) {
    calls.emplace_back("out");
    Require(last1 == first1 + 1, "out receives exactly one element");
    const std::size_t length = std::strlen(convertStep.output);
    Require(length <= static_cast<std::size_t>(last2 - first2), "scripted output fits the buffer");
    convertState = state;
    convertedElement = *first1;
    std::memcpy(first2, convertStep.output, length);
    *next1 = convertStep.consumed ? last1 : first1;
    *next2 = outputOutsideBuffer ? last2 + 1 : first2 + length;
    return convertStep.result;
}

int APS5_VABI UnshiftProbe(void*, std::uint64_t* state, char* first, char* last, char** next) {
    calls.emplace_back("unshift");
    Require(unshiftPosition < unshiftSteps.size(), "unshift is called only while the script has steps");
    const ConversionStep step = unshiftSteps[unshiftPosition++];
    const std::size_t length = std::strlen(step.output);
    Require(length <= static_cast<std::size_t>(last - first), "scripted unshift output fits the buffer");
    convertState = state;
    std::memcpy(first, step.output, length);
    *next = first + length;
    return step.result;
}

GuestLocale::Facet* APS5_VABI ReleaseProbe(GuestLocale::Facet*) {
    calls.emplace_back("release");
    return releaseResult;
}

void APS5_VABI DeleteProbe(GuestLocale::Facet*) { calls.emplace_back("delete locale"); }

std::array<std::uintptr_t, 16> scriptedStream{};
std::array<std::uintptr_t, 16> realStream{};
std::array<std::uintptr_t, 11> scriptedCodecvt{};
std::array<std::uintptr_t, 11> realCodecvt{};
std::array<std::uintptr_t, 11> localeVtable{};
GuestLocale::Facet scriptedFacet{reinterpret_cast<const GuestLocale::FacetVtable*>(scriptedCodecvt.data()), 1, 0};
GuestLocale::Facet realFacet{reinterpret_cast<const GuestLocale::FacetVtable*>(realCodecvt.data()), 1, 0};

void ResetProbes() {
    calls.clear();
    freed.clear();
    uflowResult = 0;
    overflowResult = 0;
    convertStep = {};
    unshiftSteps.clear();
    unshiftPosition = 0;
    convertedElement = 0;
    convertState = nullptr;
    outputOutsideBuffer = false;
    releaseResult = nullptr;
}

void Initialise(WideFilebuf& object, FileStream* file, const void* codecvt) {
    std::memset(static_cast<void*>(&object), 0xa5, sizeof(object));
    object.vtable = scriptedStream.data();
    object.getFirst = object.putFirst = object.getNext = object.putNext = object.getEnd = object.putEnd = nullptr;
    object.getFirstSlot = &object.getFirst;
    object.putFirstSlot = &object.putFirst;
    object.getNextSlot = &object.getNext;
    object.putNextSlot = &object.putNext;
    object.getEndSlot = &object.getEnd;
    object.putEndSlot = &object.putEnd;
    object.locale = nullptr;
    object.savedGetFirst = object.savedGetEnd = nullptr;
    object.codecvt = codecvt;
    object.wroteSome = 0;
    object.state[0] = object.state[1] = 0;
    object.closeFile = 0;
    object.file = file;
}

bool SameBytes(const WideFilebuf& left, const WideFilebuf& right) { return std::memcmp(&left, &right, sizeof(WideFilebuf)) == 0; }

void SelectPutback(WideFilebuf& object, std::uint16_t* savedFirst, std::uint16_t* savedEnd) {
    object.getFirst = object.getNext = &object.putback;
    object.getEnd = &object.putback + 1;
    object.savedGetFirst = savedFirst;
    object.savedGetEnd = savedEnd;
}

std::string ReadDescriptor(int descriptor) {
    std::array<char, 256> bytes{};
#ifdef _WIN32
    Require(::_lseeki64(descriptor, 0, SEEK_SET) == 0, "rewound the descriptor");
    const long count = ::_read(descriptor, bytes.data(), static_cast<unsigned>(bytes.size()));
#else
    const long count = static_cast<long>(::pread(descriptor, bytes.data(), bytes.size(), 0));
#endif
    Require(count >= 0, "read the descriptor back");
    return std::string(bytes.data(), static_cast<std::size_t>(count));
}

int Descriptor(FileStream& stream) {
#ifdef _WIN32
    return ::_fileno(stream.GetHandle());
#else
    return ::fileno(stream.GetHandle());
#endif
}

std::string Written(FileStream& stream) {
    Require(fflush_nid_postfix(&stream) == 0, "flushed the stream before reading it back");
    return ReadDescriptor(Descriptor(stream));
}

std::FILE* OpenReadOnly() {
#ifdef _WIN32
    return std::fopen("NUL", "rb");
#else
    return std::fopen("/dev/null", "rb");
#endif
}

void CheckOverflowStoresInPutArea() {
    std::array<std::uint16_t, 2> area{};
    ResetProbes();
    WideFilebuf object;
    Initialise(object, nullptr, &scriptedFacet);
    std::uint16_t* next = area.data();
    std::uint16_t* end = area.data() + 1;
    object.putNextSlot = &next;
    object.putEndSlot = &end;
    const WideFilebuf original = object;
    Require(WIDE(8overflowEi)(&object, Eof) == 0 && next == area.data(), "overflow of eof succeeds without storing anything");
    Require(WIDE(8overflowEi)(&object, 0x3042) == 0x3042 && area[0] == 0x3042 && next == area.data() + 1,
        "overflow stores an element through the put-area slots");
    Require(WIDE(8overflowEi)(&object, 'b') == Eof && area[1] == 0 && next == end, "overflow on a full put area without a file fails");
    Require(calls.empty() && SameBytes(object, original), "overflow without a file calls nothing and leaves the object alone");
}

void CheckOverflowWritesToFile() {
    FileStream plain(TemporaryFile::Open());
    WideFilebuf object;
    ResetProbes();
    Initialise(object, &plain, nullptr);
    Require(WIDE(8overflowEi)(&object, 'a') == 'a' && WIDE(8overflowEi)(&object, 0x3042) == 0x3042, "overflow without a codecvt puts the element");
    Require(Written(plain) == "a\xe3\x81\x82" && object.wroteSome == 0, "overflow without a codecvt writes as fputwc and sets no flag");

    FileStream converted(TemporaryFile::Open());
    Initialise(object, &converted, &realFacet);
    for (const int character : {static_cast<int>('a'), 0xe9, 0x3042, 0})
        Require(WIDE(8overflowEi)(&object, character) == character, "overflow converts an element with codecvt<wchar_t, char>");
    Require(Written(converted) == std::string("a\xc3\xa9\xe3\x81\x82\0", 7) && object.wroteSome == 1,
        "overflow writes the converted bytes and marks the stream as written");

    FileStream scripted(TemporaryFile::Open());
    std::uint16_t saved[3]{};
    Initialise(object, &scripted, &scriptedFacet);
    SelectPutback(object, saved, saved + 3);
    convertStep = {Ok, "xyz", true};
    Require(WIDE(8overflowEi)(&object, 0x12345) == 0x12345 && convertedElement == 0x2345 && convertState == object.state,
        "overflow converts the low element with the stream's own state");
    Require(object.getFirst == saved && object.getNext == saved && object.getEnd == saved + 3, "overflow leaves the putback area first");
    object.wroteSome = 0;
    convertStep = {Partial, "", true};
    Require(WIDE(8overflowEi)(&object, 'p') == 'p' && object.wroteSome == 1, "a partial conversion that took the element succeeds");
    object.wroteSome = 0;
    convertStep = {Partial, "q", false};
    Require(WIDE(8overflowEi)(&object, 'q') == Eof && object.wroteSome == 1, "a conversion that did not take the element writes its bytes and fails");
    object.wroteSome = 0;
    convertStep = {Error, "e", true};
    Require(WIDE(8overflowEi)(&object, 'e') == Eof && object.wroteSome == 0, "a failed conversion writes nothing");
    convertStep = {Noconv, "n", true};
    Require(WIDE(8overflowEi)(&object, 'n') == 'n' && object.wroteSome == 0, "an element needing no conversion is put as is");
    Require(Written(scripted) == "xyzqn", "overflow writes exactly what the conversions produced");

    outputOutsideBuffer = true;
    convertStep = {Ok, "", true};
    bool rejected = false;
    try {
        WIDE(8overflowEi)(&object, 'o');
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    Require(rejected && object.wroteSome == 0, "overflow rejects an output end outside its buffer");
    outputOutsideBuffer = false;

    FileStream readOnly(OpenReadOnly());
    Initialise(object, &readOnly, &scriptedFacet);
    convertStep = {Ok, "w", true};
    Require(WIDE(8overflowEi)(&object, 'w') == Eof && object.wroteSome == 0, "overflow fails when the file refuses the bytes");
    Initialise(object, &readOnly, nullptr);
    Require(WIDE(8overflowEi)(&object, 'w') == Eof, "overflow fails when the file refuses the element");
}

void CheckPbackfail() {
    std::uint16_t text[] = {'a', 0xffff, 'c'};
    ResetProbes();
    WideFilebuf object;
    Initialise(object, nullptr, nullptr);
    object.getFirst = text;
    object.getNext = text + 3;
    object.getEnd = text + 3;
    Require(WIDE(9pbackfailEi)(&object, 'c') == 'c' && object.getNext == text + 2, "pbackfail backs up over a matching element");
    Require(WIDE(9pbackfailEi)(&object, 'x') == Eof && object.getNext == text + 2, "pbackfail refuses another element without a file");
    Require(WIDE(9pbackfailEi)(&object, 0xffff) == 0xffff && object.getNext == text + 1, "pbackfail tells 0xffff from eof");
    Require(WIDE(9pbackfailEi)(&object, Eof) == 0 && object.getNext == text, "pbackfail of eof backs up and succeeds");
    Require(WIDE(9pbackfailEi)(&object, Eof) == Eof && object.getNext == text, "pbackfail stops at the start of the get area");

    FileStream stream(TemporaryFile::Open());
    Require(std::fputs("abc", stream.GetHandle()) >= 0, "seeded the stream");
    std::rewind(stream.GetHandle());
    Initialise(object, &stream, nullptr);
    Require(WIDE(9pbackfailEi)(&object, Eof) == Eof, "pbackfail of eof with nothing to back up fails");
    Require(WIDE(9pbackfailEi)(&object, 'z') == 'z' && object.getNext == nullptr, "pbackfail without a codecvt hands the element to the file");
    Require(fgetwc_nid_postfix(&stream) == 'z' && fgetwc_nid_postfix(&stream) == 'a', "the file returns the element first");

    Initialise(object, &stream, &scriptedFacet);
    object.getFirst = object.getNext = text;
    object.getEnd = text + 3;
    Require(WIDE(9pbackfailEi)(&object, 0x3042) == 0x3042 && object.putback == 0x3042, "pbackfail with a codecvt keeps the element");
    Require(object.getFirst == &object.putback && object.getNext == &object.putback && object.getEnd == &object.putback + 1 &&
        object.savedGetFirst == text && object.savedGetEnd == text + 3, "pbackfail selects the putback area and saves the get area");
    Require(WIDE(9pbackfailEi)(&object, 'y') == Eof && object.putback == 0x3042, "a second element finds no room");
    object.getNext = &object.putback + 1;
    Require(WIDE(9pbackfailEi)(&object, 'y') == 'y' && object.putback == 'y' && object.getNext == &object.putback &&
        object.savedGetFirst == text && object.savedGetEnd == text + 3, "a used putback area is filled again and keeps the saved get area");
    Require(calls.empty(), "pbackfail calls no virtual");
}

void CheckUnderflow() {
    std::uint16_t text[] = {0xffff, 'b'};
    ResetProbes();
    WideFilebuf object;
    Initialise(object, nullptr, nullptr);
    object.getFirst = object.getNext = text;
    object.getEnd = text + 1;
    WideFilebuf original = object;
    Require(WIDE(9underflowEv)(&object) == 0xffff && calls.empty() && SameBytes(object, original), "underflow returns the buffered element");
    object.getNext = text + 1;
    original = object;
    uflowResult = 0x3042;
    Require(WIDE(9underflowEv)(&object) == 0x3042 && calls == std::vector<std::string>({"uflow", "pbackfail 12354"}) && SameBytes(object, original),
        "underflow on an exhausted get area calls uflow, then pbackfail with its result");
    calls.clear();
    uflowResult = Eof;
    Require(WIDE(9underflowEv)(&object) == Eof && calls == std::vector<std::string>({"uflow"}), "underflow returns eof when uflow fails");

    FileStream stream(TemporaryFile::Open());
    Initialise(object, &stream, &scriptedFacet);
    object.vtable = realStream.data();
    uflowResult = 0x3042;
    calls.clear();
    Require(WIDE(9underflowEv)(&object) == 0x3042 && WIDE(9underflowEv)(&object) == 0x3042 && calls == std::vector<std::string>({"uflow"}),
        "underflow peeks: a second call returns the element kept by pbackfail");
}

void CheckEndwrite() {
    FileStream stream(TemporaryFile::Open());
    WideFilebuf object;
    ResetProbes();
    Initialise(object, &stream, nullptr);
    object.wroteSome = 1;
    Require(WIDE(9_EndwriteEv)(&object), "_Endwrite without a codecvt succeeds");
    Initialise(object, &stream, &scriptedFacet);
    Require(WIDE(9_EndwriteEv)(&object) && calls.empty(), "_Endwrite with nothing written succeeds without any call");

    object.wroteSome = 1;
    overflowResult = Eof;
    Require(!WIDE(9_EndwriteEv)(&object) && calls == std::vector<std::string>({"overflow -1"}) && object.wroteSome == 1, "_Endwrite fails when overflow fails");
    overflowResult = 0;
    calls.clear();
    unshiftSteps = {{Partial, "s1", true}, {Ok, "s2", true}};
    Require(WIDE(9_EndwriteEv)(&object) && object.wroteSome == 0 && convertState == object.state &&
        calls == std::vector<std::string>({"overflow -1", "always_noconv", "unshift", "always_noconv", "unshift"}), "_Endwrite writes the whole shift sequence");
    Require(Written(stream) == "s1s2", "_Endwrite writes the shift bytes in order");
    object.wroteSome = 1;
    unshiftSteps.push_back({Error, "", true});
    Require(!WIDE(9_EndwriteEv)(&object) && object.wroteSome == 1, "_Endwrite fails when unshift fails");

    Initialise(object, &stream, &realFacet);
    Require(WIDE(8overflowEi)(&object, 'a') == 'a' && object.wroteSome == 1 && WIDE(9_EndwriteEv)(&object) && object.wroteSome == 0,
        "_Endwrite finishes a stream written with codecvt<wchar_t, char>");
    Require(Written(stream) == "s1s2a", "codecvt<wchar_t, char> needs no shift bytes");
}

struct LocaleHolder {
    const void* implementation;
};

WideFilebuf* MakeOwned(FileStream* file, const void* codecvt, bool closeFile, std::size_t wroteSomeOffset, const void* const* locale) {
    auto* object = static_cast<WideFilebuf*>(std::malloc(sizeof(WideFilebuf)));
    Require(object != nullptr, "allocated an object");
    Initialise(*object, file, codecvt);
    object->closeFile = closeFile ? 1 : 0;
    object->locale = locale;
    reinterpret_cast<unsigned char*>(object)[wroteSomeOffset] = 1;
    return object;
}

bool Freed(const void* pointer) { return std::count(freed.begin(), freed.end(), pointer) == 1; }

void CheckDestructor(Destructor destroy, bool deletes, std::size_t wroteSomeOffset) {
    GuestLocale::Implementation implementation{};
    implementation.base.vtable = reinterpret_cast<const GuestLocale::FacetVtable*>(localeVtable.data());
    implementation.base.references = 1;

    ResetProbes();
    auto* holder = static_cast<LocaleHolder*>(std::malloc(sizeof(LocaleHolder)));
    Require(holder != nullptr, "allocated a locale");
    holder->implementation = &implementation;
    releaseResult = &implementation.base;
    WideFilebuf* object = MakeOwned(nullptr, &scriptedFacet, true, wroteSomeOffset, &holder->implementation);
    destroy(object);
    Require(calls == std::vector<std::string>({"release", "delete locale"}), "a closed stream's destructor only releases its locale");
    Require(Freed(holder) && Freed(object) == deletes && freed.size() == (deletes ? 2u : 1u), "the destructor frees the locale and, when deleting, the object");
    std::free(holder);
    std::free(object);

    ResetProbes();
    FileStream borrowed(TemporaryFile::Open());
    std::uint16_t saved[2]{};
    object = MakeOwned(&borrowed, &scriptedFacet, false, wroteSomeOffset, nullptr);
    SelectPutback(*object, saved, saved + 2);
    destroy(object);
    Require(calls.empty() && borrowed.IsOpen() && Freed(object) == deletes, "a borrowed file stays open and gets no shift sequence");
    Require(object->getFirst == saved && object->getNext == saved && object->getEnd == saved + 2, "the destructor leaves the putback area");
    std::free(object);

    ResetProbes();
    auto* owned = new FileStream(TemporaryFile::Open(), true);
    Require(std::fputs("text", owned->GetHandle()) >= 0, "wrote to the owned file");
#ifdef _WIN32
    const int copy = ::_dup(Descriptor(*owned));
#else
    const int copy = ::dup(Descriptor(*owned));
#endif
    Require(copy >= 0, "kept a second descriptor of the owned file");
    unshiftSteps = {{Ok, "-end", true}};
    object = MakeOwned(owned, &scriptedFacet, true, wroteSomeOffset, nullptr);
    destroy(object);
    Require(calls == std::vector<std::string>({"always_noconv", "unshift"}), "the destructor ends the conversion without a derived class's overflow");
    Require(ReadDescriptor(copy) == "text-end", "the destructor writes the shift sequence and closes the file");
    Require(fclose_nid_postfix(owned) == Eof, "the file was closed by the destructor");
#ifdef _WIN32
    ::_close(copy);
#else
    ::close(copy);
#endif
    std::free(object);

    RequireGuestFault([&] { destroy(nullptr); }, "the destructor faults on a null object");
}

void CheckFaults() {
    WideFilebuf object;
    FileStream stream(TemporaryFile::Open());
    ResetProbes();
    RequireGuestFault([] { WIDE(8overflowEi)(nullptr, 'a'); }, "overflow faults on a null object");
    RequireGuestFault([] { WIDE(9pbackfailEi)(nullptr, 'a'); }, "pbackfail faults on a null object");
    RequireGuestFault([] { WIDE(9underflowEv)(nullptr); }, "underflow faults on a null object");
    RequireGuestFault([] { WIDE(9_EndwriteEv)(nullptr); }, "_Endwrite faults on a null object");

    Initialise(object, &stream, &scriptedFacet);
    object.putNextSlot = nullptr;
    RequireGuestFault([&] { WIDE(8overflowEi)(&object, 'a'); }, "overflow faults on a null put-next slot");
    Initialise(object, &stream, &scriptedFacet);
    object.putNext = &object.putback;
    object.putEndSlot = nullptr;
    RequireGuestFault([&] { WIDE(8overflowEi)(&object, 'a'); }, "overflow faults on a null put-end slot");
    Initialise(object, &stream, &scriptedFacet);
    object.getFirstSlot = nullptr;
    RequireGuestFault([&] { WIDE(8overflowEi)(&object, 'a'); }, "overflow faults on a null get-first slot");
    GuestLocale::Facet noVtable{nullptr, 1, 0};
    Initialise(object, &stream, &noVtable);
    RequireGuestFault([&] { WIDE(8overflowEi)(&object, 'a'); }, "overflow faults on a codecvt without a vtable");
    Initialise(object, &stream, &scriptedFacet);
    object.getNextSlot = nullptr;
    RequireGuestFault([&] { WIDE(9pbackfailEi)(&object, 'a'); }, "pbackfail faults on a null get-next slot");
    Initialise(object, &stream, nullptr);
    object.vtable = nullptr;
    RequireGuestFault([&] { WIDE(9underflowEv)(&object); }, "underflow faults on a null vtable");
    Require(calls.empty(), "no virtual was called before the faults");
}

}

int main() {
    const std::array<void*, 10> api{
        reinterpret_cast<void*>(&TestAllocate), reinterpret_cast<void*>(&TestFree),
        reinterpret_cast<void*>(&TestCalloc), reinterpret_cast<void*>(&TestReallocate),
        reinterpret_cast<void*>(&TestAlign), reinterpret_cast<void*>(&TestRealign),
        reinterpret_cast<void*>(&TestPosixAlign), nullptr, nullptr, nullptr};
    ApplicationHeapRegister_nid_no_patch(api.data());

    scriptedStream[4] = reinterpret_cast<std::uintptr_t>(&OverflowProbe);
    scriptedStream[5] = reinterpret_cast<std::uintptr_t>(&PbackfailProbe);
    scriptedStream[8] = reinterpret_cast<std::uintptr_t>(&UflowProbe);
    realStream[4] = reinterpret_cast<std::uintptr_t>(&WIDE(8overflowEi));
    realStream[5] = reinterpret_cast<std::uintptr_t>(&WIDE(9pbackfailEi));
    realStream[8] = reinterpret_cast<std::uintptr_t>(&UflowProbe);
    scriptedCodecvt[4] = reinterpret_cast<std::uintptr_t>(&AlwaysNoconvProbe);
    scriptedCodecvt[8] = reinterpret_cast<std::uintptr_t>(&ConvertProbe);
    scriptedCodecvt[9] = reinterpret_cast<std::uintptr_t>(&UnshiftProbe);
    realCodecvt[4] = reinterpret_cast<std::uintptr_t>(&AlwaysNoconvProbe);
    realCodecvt[8] = reinterpret_cast<std::uintptr_t>(&_ZNKSt7codecvtIwc9_MbstatetE6do_outERS0_PKwS4_RS4_PcS6_RS6__nid_postfix);
    realCodecvt[9] = reinterpret_cast<std::uintptr_t>(&_ZNKSt7codecvtIwc9_MbstatetE10do_unshiftERS0_PcS3_RS3__nid_postfix);
    localeVtable[1] = reinterpret_cast<std::uintptr_t>(&DeleteProbe);
    localeVtable[3] = reinterpret_cast<std::uintptr_t>(&ReleaseProbe);

    CheckOverflowStoresInPutArea();
    CheckOverflowWritesToFile();
    CheckPbackfail();
    CheckUnderflow();
    CheckEndwrite();
    for (const auto destroy : {&WIDE(D1Ev), &WIDE(D2Ev)}) CheckDestructor(destroy, false, offsetof(WideFilebuf, wroteSome));
    CheckDestructor(&WIDE(D0Ev), true, offsetof(WideFilebuf, wroteSome));
    for (const auto destroy : {&NARROW(D1Ev), &NARROW(D2Ev)}) CheckDestructor(destroy, false, NarrowWroteSomeOffset);
    CheckDestructor(&NARROW(D0Ev), true, NarrowWroteSomeOffset);
    CheckFaults();
    std::puts("filebuf wide: overflow, pbackfail, underflow, _Endwrite and destructor checks passed");
    return 0;
}
