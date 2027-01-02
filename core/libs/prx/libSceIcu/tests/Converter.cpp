#include "prx/libSceIcu/libSceIcu.hpp"
#include "tests/GuardedBuffer.hpp"
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <stdexcept>
#include <string>

#ifdef __linux__
namespace {
thread_local bool refuseHostAllocations = false;
}

void* operator new(std::size_t bytes) {
    if (refuseHostAllocations) throw std::bad_alloc();
    if (void* pointer = std::malloc(bytes ? bytes : 1)) return pointer;
    throw std::bad_alloc();
}
void operator delete(void* pointer) noexcept { std::free(pointer); }
void operator delete(void* pointer, std::size_t) noexcept { std::free(pointer); }
#endif

namespace {

constexpr std::int32_t Success = 0;
constexpr std::int32_t IllegalArgument = 1;
constexpr std::int32_t MemoryAllocationError = 7;
constexpr std::int32_t IndexOutOfBounds = 8;
constexpr std::int32_t BufferOverflow = 15;
constexpr std::int32_t NotTerminated = -124;
constexpr std::int32_t Latin1Type = 3;
constexpr std::int32_t Utf8Type = 4;
constexpr std::int32_t Utf16BigEndianType = 5;
constexpr std::int32_t Utf32Type = 30;
constexpr std::int32_t UsAsciiType = 26;
constexpr std::int32_t IbmPlatform = 0;

void Expect(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "failed: %s\n", what);
    std::abort();
}

void ExpectInt(std::int64_t actual, std::int64_t expected, const char* what) {
    if (actual == expected) return;
    std::fprintf(stderr, "%s returned %lld, expected %lld\n", what, static_cast<long long>(actual), static_cast<long long>(expected));
    std::abort();
}

void ExpectBytes(const char* actual, const char* expected, std::size_t length, const char* what) {
    Expect(std::memcmp(actual, expected, length) == 0, what);
}

template <typename Exception, typename Function>
void ExpectThrow(Function function, const char* what) {
    try {
        function();
    } catch (const Exception&) {
        return;
    }
    Expect(false, what);
}

Icu::Converter* Open(const char* name) {
    std::int32_t error = Success;
    auto* converter = ucnv_open_nid_postfix(name, &error);
    ExpectInt(error, Success, name);
    Expect(converter != nullptr, name);
    return converter;
}

void TestCloneStorage() {
    auto* source = Open("UTF-8");
    std::int32_t needed = 0;
    std::int32_t status = BufferOverflow;
    Expect(!ucnv_safeClone_nid_postfix(source, nullptr, &needed, &status), "failure short circuit");
    ExpectInt(status, BufferOverflow, "existing error");
    ExpectInt(needed, 0, "preflight skipped");
    Expect(!ucnv_safeClone_nid_postfix(source, nullptr, &needed, nullptr), "null status");
    status = Success;
    Expect(!ucnv_safeClone_nid_postfix(nullptr, nullptr, &needed, &status), "null converter");
    ExpectInt(status, IllegalArgument, "null converter status");
    status = Success;
    Expect(!ucnv_safeClone_nid_postfix(source, nullptr, &needed, &status), "preflight");
    ExpectInt(status, Success, "preflight status");

    alignas(16) std::array<unsigned char, 4096> storage;
    storage.fill(0x5a);
    Expect(needed > 0 && needed + 32 < static_cast<std::int32_t>(storage.size()), "clone storage size");
    auto size = -1;
    Expect(!ucnv_safeClone_nid_postfix(source, storage.data(), &size, &status), "negative preflight");
    ExpectInt(size, needed, "repeat preflight");
    auto* local = ucnv_safeClone_nid_postfix(source, storage.data(), &size, &status);
    Expect(local == reinterpret_cast<Icu::Converter*>(storage.data()), "exact caller buffer");
    ExpectInt(status, Success, "exact status");
    ExpectInt(storage[needed], 0x5a, "caller buffer guard");
    ucnv_close_nid_postfix(local);

    size = needed + 16;
    storage.fill(0x5a);
    local = ucnv_safeClone_nid_postfix(source, storage.data() + 1, &size, &status);
    const auto address = reinterpret_cast<std::uintptr_t>(local);
    Expect(address > reinterpret_cast<std::uintptr_t>(storage.data()) &&
           address <= reinterpret_cast<std::uintptr_t>(storage.data() + 16), "aligned within buffer");
    ExpectInt(storage.front(), 0x5a, "leading guard");
    ExpectInt(storage[needed + 16], 0x5a, "trailing guard");
    ExpectInt(status, Success, "unaligned status");
    ucnv_close_nid_postfix(local);

    storage.fill(0x5a);
    size = needed - 1;
    auto* allocated = ucnv_safeClone_nid_postfix(source, storage.data(), &size, &status);
    Expect(allocated && allocated != source, "short buffer allocation");
    ExpectInt(status, -126, "short buffer warning");
    ExpectInt(size, needed, "short buffer size");
    for (auto byte : storage) ExpectInt(byte, 0x5a, "short buffer left untouched");
    ucnv_close_nid_postfix(allocated);
    status = Success;
    allocated = ucnv_safeClone_nid_postfix(source, nullptr, nullptr, &status);
    Expect(allocated && allocated != source, "no size allocation");
    ExpectInt(status, -126, "no size warning");
    ucnv_close_nid_postfix(allocated);
    ucnv_close_nid_postfix(source);
}

void TestCloneGuards() {
    auto* source = Open("UTF-8");
    std::int32_t needed = 0;
    std::int32_t status = Success;
    ucnv_safeClone_nid_postfix(source, nullptr, &needed, &status);
    Expect(needed > 0 && status == Success, "guard preflight");
    GuardedBuffer buffer;
    auto* end = buffer.At(needed);
    auto capacity = needed;
    auto* copy = ucnv_safeClone_nid_postfix(source, end, &capacity, &status);
    Expect(copy == reinterpret_cast<Icu::Converter*>(end) && status == Success, "last writable byte");
    ucnv_close_nid_postfix(copy);
    buffer.ReadOnly();
    ExpectThrow<std::runtime_error>([&] { ucnv_safeClone_nid_postfix(source, end, &capacity, &status); },
                                    "read-only destination");
    GuardedBuffer control;
    auto* size = control.At<std::int32_t>(2);
    size[0] = 0;
    size[1] = BufferOverflow;
    control.ReadOnly();
    ExpectThrow<std::runtime_error>([&] { ucnv_safeClone_nid_postfix(source, nullptr, size, &status); },
                                    "read-only preflight output");
    ExpectThrow<std::runtime_error>([&] { ucnv_safeClone_nid_postfix(source, nullptr, nullptr, size); },
                                    "read-only warning output");
    buffer.NoAccess();
    auto* blocked = reinterpret_cast<std::int32_t*>(end);
    Expect(!ucnv_safeClone_nid_postfix(source, end, blocked, size + 1), "failure ignores buffer and capacity");
    capacity = 1;
    status = Success;
    copy = ucnv_safeClone_nid_postfix(source, end, &capacity, &status);
    Expect(copy && status == -126 && capacity == needed, "short inaccessible storage is not used");
    ucnv_close_nid_postfix(copy);
    ucnv_close_nid_postfix(source);
}

void TestCloneState() {
    auto* source = Open("UTF-8");
    ucnv_setFallback_nid_postfix(source, 1);
    std::int32_t status = Success;
    const char prefix[] = "\xe2\x82";
    const char* input = prefix;
    char16_t result[4]{};
    char16_t* out = result;
    ucnv_toUnicode_nid_postfix(source, &out, result + 4, &input, prefix + 2, nullptr, 0, &status);
    ExpectInt(status, Success, "pending UTF-8 prefix");
    Expect(out == result, "incomplete character");
    auto* clone = ucnv_safeClone_nid_postfix(source, nullptr, nullptr, &status);
    Expect(clone != nullptr, "clone with pending input");
    status = Success;
    ucnv_reset_nid_postfix(source);
    ucnv_setFallback_nid_postfix(source, 0);
    ucnv_close_nid_postfix(source);
    ExpectInt(ucnv_usesFallback_nid_postfix(clone), 1, "independent fallback flag");
    ExpectInt(ucnv_toUCountPending_nid_postfix(clone, &status), 2, "independent prefix");
    const char suffix[] = "\xac";
    input = suffix;
    ucnv_toUnicode_nid_postfix(clone, &out, result + 4, &input, suffix + 1, nullptr, 1, &status);
    ExpectInt(status, Success, "finish cloned input");
    ExpectInt(out - result, 1, "completed character count");
    ExpectInt(result[0], 0x20ac, "completed character");
    ucnv_close_nid_postfix(clone);
}

struct CloneEvents {
    int from;
    int to;
    int closed;
    const void* replacement;
};

void APS5_VABI TrackFromU(const void* context, Icu::ConverterFromUnicodeArgs*, const char16_t*, std::int32_t,
                         std::int32_t, std::int32_t reason, std::int32_t*) {
    auto* events = static_cast<CloneEvents*>(const_cast<void*>(context));
    if (reason == 5) ++events->from;
    if (reason == 4) ++events->closed;
}

void APS5_VABI TrackToU(const void* context, Icu::ConverterToUnicodeArgs* args, const char*, std::int32_t,
                       std::int32_t reason, std::int32_t* error) {
    auto* events = static_cast<CloneEvents*>(const_cast<void*>(context));
    if (reason == 5) {
        ++events->to;
        if (events->replacement) {
            UConverter* converter = nullptr;
            std::memcpy(&converter, reinterpret_cast<const unsigned char*>(args) + 8, sizeof(converter));
            ucnv_setToUCallBack(converter, TrackToU, events->replacement, nullptr, nullptr, error);
            ExpectInt(*error, Success, "rebind cloned callback");
        }
    }
    if (reason == 4) ++events->closed;
}

struct CloneFailure {
    int abortOn;
    int notifications;
    int closes;
};

void ThrowOnClone(const void* context, int direction, int reason) {
    auto& state = *static_cast<CloneFailure*>(const_cast<void*>(context));
    if (reason == 5) {
        ++state.notifications;
        if (state.abortOn == direction) throw std::runtime_error("clone callback refused");
    }
    if (reason == 4) ++state.closes;
}

void APS5_VABI FailToU(const void* context, Icu::ConverterToUnicodeArgs*, const char*, std::int32_t,
                       std::int32_t reason, std::int32_t*) {
    ThrowOnClone(context, 1, reason);
}

void APS5_VABI FailFromU(const void* context, Icu::ConverterFromUnicodeArgs*, const char16_t*, std::int32_t,
                         std::int32_t, std::int32_t reason, std::int32_t*) {
    ThrowOnClone(context, 2, reason);
}

void TestCloneFailure() {
    for (const int direction : {1, 2}) {
        for (const bool local : {false, true}) {
            CloneFailure state{direction, 0, 0};
            auto* source = Open("UTF-8");
            auto* handle = reinterpret_cast<UConverter*>(source);
            std::int32_t status = Success;
            ucnv_setToUCallBack(handle, FailToU, &state, nullptr, nullptr, &status);
            ucnv_setFromUCallBack(handle, FailFromU, &state, nullptr, nullptr, &status);
            ExpectInt(status, Success, "install throwing callbacks");
            alignas(16) std::array<unsigned char, 1024> storage{};
            std::int32_t capacity = storage.size();
            ExpectThrow<std::runtime_error>([&] {
                ucnv_safeClone_nid_postfix(source, local ? storage.data() : nullptr, local ? &capacity : nullptr, &status);
            }, "failed notification escapes the wrapper");
            ExpectInt(state.notifications, direction, "stop after the first callback exception");
            ExpectInt(state.closes, direction, "retire all initialized clone bindings");
            state.abortOn = 0;
            status = Success;
            auto* copy = ucnv_safeClone_nid_postfix(source, local ? storage.data() : nullptr, local ? &capacity : nullptr, &status);
            Expect(copy && status <= 0, "source still clones after a failure");
            ExpectInt(state.notifications, direction + 2, "both retry notifications");
            ucnv_close_nid_postfix(source);
            ucnv_close_nid_postfix(copy);
            ExpectInt(state.closes, direction + 4, "source and retry close independently");
        }
    }
}

void TestCloneCallbacks() {
    for (bool rebind : {false, true}) {
        auto* source = Open("UTF-8");
        auto* current = reinterpret_cast<UConverter*>(source);
        CloneEvents initial{}, other{}, replacement{};
        if (rebind) initial.replacement = &replacement;
        std::int32_t status = Success;
        ucnv_setToUCallBack(current, TrackToU, &initial, nullptr, nullptr, &status);
        ucnv_setFromUCallBack(current, TrackFromU, &initial, nullptr, nullptr, &status);
        ExpectInt(status, Success, "install callbacks");
        auto* clone = ucnv_safeClone_nid_postfix(source, nullptr, nullptr, &status);
        Expect(clone != nullptr, "clone callbacks");
        ExpectInt(initial.to, 1, "to notification");
        ExpectInt(initial.from, 1, "from notification");
        status = Success;
        ucnv_setToUCallBack(current, TrackToU, &other, nullptr, nullptr, &status);
        ucnv_setFromUCallBack(current, TrackFromU, &other, nullptr, nullptr, &status);
        ExpectInt(status, Success, "change source callbacks");
        ucnv_close_nid_postfix(source);
        ExpectInt(other.closed, 2, "source close notifications");
        Icu::ConverterToUCallback to = nullptr;
        Icu::ConverterFromUCallback from = nullptr;
        const void* context = nullptr;
        current = reinterpret_cast<UConverter*>(clone);
        ucnv_getToUCallBack_nid_postfix(current, &to, &context);
        Expect(to == TrackToU && context == (rebind ? &replacement : &initial), "cloned to callback");
        ucnv_getFromUCallBack_nid_postfix(current, &from, &context);
        Expect(from == TrackFromU && context == &initial, "cloned from callback");
        ucnv_close_nid_postfix(clone);
        ExpectInt(initial.closed, rebind ? 1 : 2, "cloned close notifications");
        ExpectInt(replacement.closed, rebind ? 1 : 0, "replacement close notification");
        ExpectInt(other.closed, 2, "no extra original notifications");
    }
}

void TestOpen() {
    auto* utf8 = Open("utf8");
    std::int32_t error = Success;
    Expect(std::strcmp(ucnv_getName_nid_postfix(utf8, &error), "UTF-8") == 0, "ucnv_getName(utf8)");
    ExpectInt(ucnv_getType_nid_postfix(utf8), Utf8Type, "ucnv_getType(UTF-8)");
    ExpectInt(ucnv_getMaxCharSize_nid_postfix(utf8), 3, "ucnv_getMaxCharSize(UTF-8)");
    ExpectInt(ucnv_getMinCharSize_nid_postfix(utf8), 1, "ucnv_getMinCharSize(UTF-8)");
    ExpectInt(ucnv_isFixedWidth_nid_postfix(utf8, &error), 0, "ucnv_isFixedWidth(UTF-8)");
    ExpectInt(ucnv_isAmbiguous_nid_postfix(utf8), 0, "ucnv_isAmbiguous(UTF-8)");
    ExpectInt(ucnv_getCCSID_nid_postfix(utf8, &error), 1208, "ucnv_getCCSID(UTF-8)");
    ExpectInt(ucnv_getPlatform_nid_postfix(utf8, &error), IbmPlatform, "ucnv_getPlatform(UTF-8)");
    ExpectInt(error, Success, "UTF-8 queries status");
    ExpectInt(ucnv_usesFallback_nid_postfix(utf8), 0, "ucnv_usesFallback default");
    ucnv_setFallback_nid_postfix(utf8, 1);
    ExpectInt(ucnv_usesFallback_nid_postfix(utf8), 1, "ucnv_usesFallback after set");
    std::int8_t starters[256] = {};
    ucnv_getStarters_nid_postfix(utf8, starters, &error);
    ExpectInt(error, IllegalArgument, "ucnv_getStarters(UTF-8)");
    ucnv_close_nid_postfix(utf8);

    auto* latin1 = Open("ISO-8859-1");
    error = Success;
    Expect(std::strcmp(ucnv_getName_nid_postfix(latin1, &error), "ISO-8859-1") == 0, "ucnv_getName(ISO-8859-1)");
    ExpectInt(ucnv_getType_nid_postfix(latin1), Latin1Type, "ucnv_getType(ISO-8859-1)");
    ExpectInt(ucnv_getCCSID_nid_postfix(latin1, &error), 819, "ucnv_getCCSID(ISO-8859-1)");
    ucnv_close_nid_postfix(latin1);

    auto* ascii = Open("US-ASCII");
    ExpectInt(ucnv_getType_nid_postfix(ascii), UsAsciiType, "ucnv_getType(US-ASCII)");
    ExpectInt(ucnv_isFixedWidth_nid_postfix(ascii, &error), 1, "ucnv_isFixedWidth(US-ASCII)");
    ucnv_close_nid_postfix(ascii);

    auto* utf32 = Open("UTF-32");
    ExpectInt(ucnv_getType_nid_postfix(utf32), Utf32Type, "ucnv_getType(UTF-32)");
    ExpectInt(ucnv_isFixedWidth_nid_postfix(utf32, &error), 1, "ucnv_isFixedWidth(UTF-32)");
    ucnv_close_nid_postfix(utf32);

    error = Success;
    auto* wide = ucnv_openU_nid_postfix(u"UTF-16BE", &error);
    ExpectInt(error, Success, "ucnv_openU status");
    Expect(std::strcmp(ucnv_getName_nid_postfix(wide, &error), "UTF-16BE") == 0, "ucnv_getName(openU)");
    ExpectInt(ucnv_getType_nid_postfix(wide), Utf16BigEndianType, "ucnv_getType(UTF-16BE)");
    ucnv_close_nid_postfix(wide);

    error = Success;
    Expect(ucnv_open_nid_postfix("", &error) == nullptr, "ucnv_open(empty)");
    ExpectInt(error, IllegalArgument, "ucnv_open(empty) status");
    error = Success;
    const std::string longName(60, 'a');
    Expect(ucnv_open_nid_postfix(longName.c_str(), &error) == nullptr, "ucnv_open(long)");
    ExpectInt(error, IllegalArgument, "ucnv_open(long) status");
    error = Success;
    const std::u16string longWide(60, u'a');
    Expect(ucnv_openU_nid_postfix(longWide.c_str(), &error) == nullptr, "ucnv_openU(long)");
    ExpectInt(error, IllegalArgument, "ucnv_openU(long) status");
    error = BufferOverflow;
    Expect(ucnv_open_nid_postfix("UTF-8", &error) == nullptr, "ucnv_open(failed status)");
    ExpectInt(error, BufferOverflow, "ucnv_open(failed status) keeps status");
    Expect(ucnv_open_nid_postfix(nullptr, &error) == nullptr, "ucnv_open(null, failed status)");
    Expect(ucnv_open_nid_postfix("UTF-8", nullptr) == nullptr, "ucnv_open(null status)");
    ucnv_close_nid_postfix(nullptr);
    ucnv_reset_nid_postfix(nullptr);
}

void TestUnsupported() {
    std::int32_t error = Success;
    ExpectThrow<std::runtime_error>([&] { ucnv_open_nid_postfix("Shift_JIS", &error); }, "ucnv_open(Shift_JIS)");
    error = Success;
    ExpectThrow<std::runtime_error>([&] { ucnv_open_nid_postfix(nullptr, &error); }, "ucnv_open(default)");
    error = Success;
    ExpectThrow<std::runtime_error>([&] { ucnv_openU_nid_postfix(nullptr, &error); }, "ucnv_openU(default)");
    error = Success;
    ExpectThrow<std::runtime_error>([&] { ucnv_openU_nid_postfix(u"UTF-\u00e9", &error); }, "ucnv_openU(non-ASCII)");
    error = Success;
    ExpectThrow<std::runtime_error>([&] { ucnv_open_nid_postfix("cp1252", &error); }, "ucnv_open(alias of a converter without data)");
    error = Success;
    {
        auto* latin1Alias = ucnv_open_nid_postfix("latin1", &error);
        ExpectInt(error, Success, "ucnv_open(latin1 alias) status");
        Expect(latin1Alias != nullptr, "ucnv_open(latin1 alias)");
        Expect(std::strcmp(ucnv_getName_nid_postfix(latin1Alias, &error), "ISO-8859-1") == 0, "ucnv_open(latin1 alias) name");
        ucnv_close_nid_postfix(latin1Alias);
    }
    auto* utf7 = Open("UTF-7");
    error = Success;
    ExpectInt(ucnv_getCCSID_nid_postfix(utf7, &error), 0, "ucnv_getCCSID(UTF-7)");
    ExpectInt(error, Success, "ucnv_getCCSID(UTF-7) status");
    ucnv_close_nid_postfix(utf7);
    char target[8] = {};
    error = Success;
    ExpectThrow<std::runtime_error>([&] { ucnv_convert_nid_postfix("UTF-8", "Shift_JIS", target, 8, "a", 1, &error); },
                                    "ucnv_convert(Shift_JIS)");
    error = Success;
    ExpectThrow<std::runtime_error>([&] { ucnv_convert_nid_postfix(nullptr, "UTF-8", target, 8, "a", 1, &error); },
                                    "ucnv_convert(default target)");
    ExpectThrow<std::invalid_argument>([] { ucnv_getMaxCharSize_nid_postfix(nullptr); }, "ucnv_getMaxCharSize(null)");
    ExpectThrow<std::invalid_argument>([] { ucnv_getName_nid_postfix(nullptr, nullptr); }, "ucnv_getName(null status)");
}

#ifdef __linux__
void TestCreateWithoutMemory() {
    const std::string longName(60, 'A');
    for (const char* name : {"utf8", longName.c_str()}) {
        std::int32_t error = Success;
        Icu::Converter* converter = nullptr;
        bool threw = false;
        refuseHostAllocations = true;
        try {
            converter = ucnv_createConverter_nid_postfix(nullptr, name, &error);
        } catch (...) {
            threw = true;
        }
        refuseHostAllocations = false;
        Expect(!threw && converter == nullptr, "a name copy without memory returns no converter");
        ExpectInt(error, MemoryAllocationError, "a name copy without memory reports U_MEMORY_ALLOCATION_ERROR");
    }
}
#endif

void TestCreate() {
    alignas(16) std::array<unsigned char, 1024> memory;
    auto* storage = reinterpret_cast<Icu::Converter*>(memory.data() + 16);
    const auto* badName = reinterpret_cast<const char*>(std::uintptr_t{1});
    auto* badStorage = reinterpret_cast<Icu::Converter*>(std::uintptr_t{16});
    std::int32_t error = IllegalArgument;
    Expect(!ucnv_createConverter_nid_postfix(badStorage, badName, &error), "prefailed creation");
    ExpectInt(error, IllegalArgument, "prefailed creation status");
    ExpectThrow<std::invalid_argument>([&] { ucnv_createConverter_nid_postfix(storage, "UTF-8", nullptr); },
                                       "null creation status");
    error = Success;
    ExpectThrow<std::runtime_error>([&] { ucnv_createConverter_nid_postfix(storage, nullptr, &error); },
                                    "unspecified default converter");
    ExpectThrow<std::runtime_error>([&] { ucnv_createConverter_nid_postfix(storage, badName, &error); },
                                    "unreadable converter name");
    ExpectThrow<std::runtime_error>([&] { ucnv_createConverter_nid_postfix(badStorage, "UTF-8", &error); },
                                    "unwritable caller storage");
    GuardedBuffer guarded;
    auto* boundary = guarded.At(288);
    const auto caller = [](unsigned char* ptr) { return reinterpret_cast<Icu::Converter*>(ptr); };
    ExpectThrow<std::invalid_argument>([&] { ucnv_createConverter_nid_postfix(caller(boundary + 1), "utf8", &error); },
                                       "misaligned storage");
    ExpectThrow<std::runtime_error>([&] { ucnv_createConverter_nid_postfix(caller(boundary + 8), "utf8", &error); },
                                    "partly writable storage");
    for (int i = 0; i < 288; ++i) ExpectInt(boundary[i], 0xa5, "preflight before first write");
    auto* end = ucnv_createConverter_nid_postfix(caller(boundary), "utf8", &error);
    Expect(end == caller(boundary) && error == 0, "exact caller extent");
    ucnv_close_nid_postfix(end);
    guarded.ReadOnly();
    ExpectThrow<std::runtime_error>([&] { ucnv_createConverter_nid_postfix(caller(boundary), "utf8", &error); },
                                    "read-only storage");
    memory.fill(0x55);
    error = Success;
    ExpectThrow<std::runtime_error>([&] { ucnv_createConverter_nid_postfix(storage, "Shift_JIS", &error); },
                                    "converter without packaged data");
    for (const auto value : memory) ExpectInt(value, 0x55, "failed lookup leaves storage untouched");
    error = Success;
    auto* local = ucnv_createConverter_nid_postfix(storage, "utf8", &error);
    Expect(local == storage && error == 0, "caller storage identity");
    ExpectInt(ucnv_getType_nid_postfix(local), Utf8Type, "created utf8 type");
    ucnv_setFallback_nid_postfix(local, 1);
    auto* allocated = ucnv_createConverter_nid_postfix(nullptr, "latin1", &error);
    Expect(allocated && allocated != local && error == 0, "allocated converter");
    ExpectInt(ucnv_getType_nid_postfix(allocated), Latin1Type, "created latin1 type");
    char16_t text[4]{};
    ExpectInt(ucnv_toUChars_nid_postfix(local, text, 4, "\xc3\xa9", 2, &error), 1, "created UTF-8 conversion");
    Expect(text[0] == 0xe9 && text[1] == 0 && error == 0, "created UTF-8 result");
    ucnv_close_nid_postfix(local);
    ExpectInt(ucnv_toUChars_nid_postfix(allocated, text, 4, "\xc3\xa9", 2, &error), 2, "independent conversion");
    Expect(text[0] == 0xc3 && text[1] == 0xa9 && error == 0, "created latin1 result");
    ucnv_close_nid_postfix(allocated);
    error = -128;
    local = ucnv_createConverter_nid_postfix(storage, "US-ASCII", &error);
    Expect(local == storage && error == -128, "reuse under incoming warning");
    ExpectInt(ucnv_getType_nid_postfix(local), UsAsciiType, "reused type");
    ExpectInt(ucnv_usesFallback_nid_postfix(local), 0, "reuse resets state");
    ucnv_close_nid_postfix(local);
    for (int i = 0; i < 16; ++i) {
        ExpectInt(memory[i], 0x55, "leading guard");
        ExpectInt(memory[memory.size() - i - 1], 0x55, "trailing guard");
    }
}

void TestToUChars() {
    auto* utf8 = Open("UTF-8");
    const char text[] = "h\xc3\xa9\xe2\x82\xac";
    char16_t buffer[8] = {};
    std::int32_t error = Success;
    ExpectInt(ucnv_toUChars_nid_postfix(utf8, buffer, 8, text, -1, &error), 3, "ucnv_toUChars length");
    ExpectInt(error, Success, "ucnv_toUChars status");
    Expect(buffer[0] == u'h' && buffer[1] == 0x00e9 && buffer[2] == 0x20ac && buffer[3] == 0, "ucnv_toUChars output");
    error = Success;
    ExpectInt(ucnv_toUChars_nid_postfix(utf8, nullptr, 0, text, 6, &error), 3, "ucnv_toUChars preflight");
    ExpectInt(error, BufferOverflow, "ucnv_toUChars preflight status");
    char16_t exact[3] = {};
    error = Success;
    ExpectInt(ucnv_toUChars_nid_postfix(utf8, exact, 3, text, -1, &error), 3, "ucnv_toUChars exact");
    ExpectInt(error, NotTerminated, "ucnv_toUChars exact status");
    char16_t small[2] = {};
    error = Success;
    ExpectInt(ucnv_toUChars_nid_postfix(utf8, small, 2, text, -1, &error), 3, "ucnv_toUChars overflow");
    ExpectInt(error, BufferOverflow, "ucnv_toUChars overflow status");
    Expect(small[0] == u'h' && small[1] == 0x00e9, "ucnv_toUChars overflow prefix");
    error = Success;
    ExpectInt(ucnv_toUChars_nid_postfix(utf8, buffer, 8, "a\xff" "b", 3, &error), 3, "ucnv_toUChars invalid");
    ExpectInt(error, Success, "ucnv_toUChars invalid status");
    Expect(buffer[0] == u'a' && buffer[1] == 0xfffd && buffer[2] == u'b', "ucnv_toUChars substitution");
    char invalid[4] = {};
    std::int8_t invalidLength = 4;
    ucnv_getInvalidChars_nid_postfix(utf8, invalid, &invalidLength, &error);
    ExpectInt(invalidLength, 0, "ucnv_getInvalidChars after flush");
    const char bad[] = "a\xff";
    const char* badCursor = bad;
    char16_t* unitCursor = buffer;
    ucnv_toUnicode_nid_postfix(utf8, &unitCursor, buffer + 8, &badCursor, bad + 2, nullptr, 0, &error);
    ExpectInt(error, Success, "ucnv_toUnicode invalid status");
    invalidLength = 4;
    ucnv_getInvalidChars_nid_postfix(utf8, invalid, &invalidLength, &error);
    ExpectInt(error, Success, "ucnv_getInvalidChars status");
    ExpectInt(invalidLength, 1, "ucnv_getInvalidChars length");
    ExpectInt(static_cast<unsigned char>(invalid[0]), 0xff, "ucnv_getInvalidChars byte");
    invalidLength = 0;
    ucnv_getInvalidChars_nid_postfix(utf8, invalid, &invalidLength, &error);
    ExpectInt(error, IndexOutOfBounds, "ucnv_getInvalidChars small");
    error = Success;
    ExpectInt(ucnv_toUChars_nid_postfix(utf8, buffer, -1, text, -1, &error), 0, "ucnv_toUChars negative capacity");
    ExpectInt(error, IllegalArgument, "ucnv_toUChars negative capacity status");
    error = Success;
    ExpectInt(ucnv_toUChars_nid_postfix(nullptr, buffer, 8, text, -1, &error), 0, "ucnv_toUChars null converter");
    ExpectInt(error, IllegalArgument, "ucnv_toUChars null converter status");
    ucnv_close_nid_postfix(utf8);

    auto* utf16 = Open("UTF-16");
    error = Success;
    ExpectInt(ucnv_toUChars_nid_postfix(utf16, buffer, 8, "\xff\xfe\x41\x00", 4, &error), 1, "ucnv_toUChars(UTF-16 LE BOM)");
    Expect(buffer[0] == u'A' && buffer[1] == 0, "ucnv_toUChars(UTF-16 LE BOM) output");
    ucnv_close_nid_postfix(utf16);
}

void TestFromUChars() {
    auto* utf8 = Open("UTF-8");
    char buffer[16] = {};
    std::int32_t error = Success;
    ExpectInt(ucnv_fromUChars_nid_postfix(utf8, buffer, 16, u"\U0001F600", -1, &error), 4, "ucnv_fromUChars supplementary");
    ExpectInt(error, Success, "ucnv_fromUChars supplementary status");
    ExpectBytes(buffer, "\xf0\x9f\x98\x80", 5, "ucnv_fromUChars supplementary bytes");
    const char16_t lone[] = {u'a', 0xd800, u'b', 0};
    error = Success;
    ExpectInt(ucnv_fromUChars_nid_postfix(utf8, buffer, 16, lone, 3, &error), 5, "ucnv_fromUChars lone surrogate");
    ExpectBytes(buffer, "a\xef\xbf\xbd" "b", 6, "ucnv_fromUChars substitution");
    const char16_t trail[] = {0xdc00, u'a'};
    const char16_t* trailCursor = trail;
    char* byteCursor = buffer;
    error = Success;
    ucnv_fromUnicode_nid_postfix(utf8, &byteCursor, buffer + 16, &trailCursor, trail + 2, nullptr, 0, &error);
    ExpectInt(error, Success, "ucnv_fromUnicode invalid status");
    ExpectInt(byteCursor - buffer, 4, "ucnv_fromUnicode invalid length");
    char16_t invalid[4] = {};
    std::int8_t invalidLength = 4;
    ucnv_getInvalidUChars_nid_postfix(utf8, invalid, &invalidLength, &error);
    ExpectInt(error, Success, "ucnv_getInvalidUChars status");
    ExpectInt(invalidLength, 1, "ucnv_getInvalidUChars length");
    ExpectInt(invalid[0], 0xdc00, "ucnv_getInvalidUChars unit");
    ucnv_getInvalidUChars_nid_postfix(utf8, nullptr, &invalidLength, &error);
    ExpectInt(error, IllegalArgument, "ucnv_getInvalidUChars null buffer");
    error = Success;
    ExpectInt(ucnv_fromUChars_nid_postfix(utf8, nullptr, 0, u"\u20ac", -1, &error), 3, "ucnv_fromUChars preflight");
    ExpectInt(error, BufferOverflow, "ucnv_fromUChars preflight status");
    error = Success;
    ExpectInt(ucnv_fromUChars_nid_postfix(utf8, buffer, 16, u"", -1, &error), 0, "ucnv_fromUChars empty");
    ExpectInt(error, Success, "ucnv_fromUChars empty status");
    ucnv_close_nid_postfix(utf8);

    auto* utf16 = Open("UTF-16");
    error = Success;
    ExpectInt(ucnv_fromUChars_nid_postfix(utf16, buffer, 16, u"A", 1, &error), 4, "ucnv_fromUChars(UTF-16)");
    ExpectBytes(buffer, "\xff\xfe\x41\x00", 4, "ucnv_fromUChars(UTF-16) BOM");
    ucnv_close_nid_postfix(utf16);
}

void TestSubstitution() {
    auto* latin1 = Open("ISO-8859-1");
    char bytes[4] = {};
    std::int8_t length = 4;
    std::int32_t error = Success;
    ucnv_getSubstChars_nid_postfix(latin1, bytes, &length, &error);
    ExpectInt(error, Success, "ucnv_getSubstChars status");
    ExpectInt(length, 1, "ucnv_getSubstChars length");
    ExpectInt(bytes[0], 0x1a, "ucnv_getSubstChars byte");
    char buffer[8] = {};
    ExpectInt(ucnv_fromUChars_nid_postfix(latin1, buffer, 8, u"\u00e9\u20ac", 2, &error), 2, "latin1 default substitution");
    ExpectBytes(buffer, "\xe9\x1a", 3, "latin1 default substitution bytes");
    ucnv_setSubstChars_nid_postfix(latin1, "?", 1, &error);
    ExpectInt(error, Success, "ucnv_setSubstChars status");
    ExpectInt(ucnv_fromUChars_nid_postfix(latin1, buffer, 8, u"\u20ac", 1, &error), 1, "latin1 custom substitution");
    ExpectInt(buffer[0], '?', "latin1 custom substitution byte");
    ucnv_setSubstChars_nid_postfix(latin1, "??", 2, &error);
    ExpectInt(error, IllegalArgument, "ucnv_setSubstChars too long");
    error = Success;
    length = 0;
    ucnv_getSubstChars_nid_postfix(latin1, bytes, &length, &error);
    ExpectInt(error, IndexOutOfBounds, "ucnv_getSubstChars small");
    error = Success;
    ucnv_setSubstString_nid_postfix(latin1, u"<>", -1, &error);
    ExpectInt(error, Success, "ucnv_setSubstString status");
    ExpectInt(ucnv_fromUChars_nid_postfix(latin1, buffer, 8, u"a\u20ac", 2, &error), 3, "latin1 string substitution");
    ExpectBytes(buffer, "a<>", 4, "latin1 string substitution bytes");
    ucnv_setSubstString_nid_postfix(latin1, u"\u20ac", 1, &error);
    Expect(error > 0, "ucnv_setSubstString unmappable");
    ucnv_close_nid_postfix(latin1);
}

void TestStreaming() {
    auto* utf8 = Open("UTF-8");
    const char16_t source[] = u"abc";
    const char16_t* sourceCursor = source;
    char target[2] = {};
    char* targetCursor = target;
    std::int32_t error = Success;
    ucnv_fromUnicode_nid_postfix(utf8, &targetCursor, target + 2, &sourceCursor, source + 3, nullptr, 1, &error);
    ExpectInt(error, BufferOverflow, "ucnv_fromUnicode overflow");
    ExpectInt(targetCursor - target, 2, "ucnv_fromUnicode target advance");
    ExpectInt(sourceCursor - source, 2, "ucnv_fromUnicode source advance");

    ucnv_resetFromUnicode_nid_postfix(utf8);
    const char16_t lead[] = {0xd83d};
    sourceCursor = lead;
    char wide[8] = {};
    targetCursor = wide;
    error = Success;
    ucnv_fromUnicode_nid_postfix(utf8, &targetCursor, wide + 8, &sourceCursor, lead + 1, nullptr, 0, &error);
    ExpectInt(error, Success, "ucnv_fromUnicode partial");
    ExpectInt(targetCursor - wide, 0, "ucnv_fromUnicode partial output");
    ExpectInt(ucnv_fromUCountPending_nid_postfix(utf8, &error), 1, "ucnv_fromUCountPending");
    const char16_t trail[] = {0xde00};
    sourceCursor = trail;
    ucnv_fromUnicode_nid_postfix(utf8, &targetCursor, wide + 8, &sourceCursor, trail + 1, nullptr, 1, &error);
    ExpectInt(error, Success, "ucnv_fromUnicode completion");
    ExpectInt(targetCursor - wide, 4, "ucnv_fromUnicode completion length");
    ExpectBytes(wide, "\xf0\x9f\x98\x80", 4, "ucnv_fromUnicode completion bytes");

    const char partial[] = "\xe2\x82";
    const char* byteCursor = partial;
    char16_t units[4] = {};
    char16_t* unitCursor = units;
    ucnv_toUnicode_nid_postfix(utf8, &unitCursor, units + 4, &byteCursor, partial + 2, nullptr, 0, &error);
    ExpectInt(error, Success, "ucnv_toUnicode partial");
    ExpectInt(unitCursor - units, 0, "ucnv_toUnicode partial output");
    ExpectInt(ucnv_toUCountPending_nid_postfix(utf8, &error), 2, "ucnv_toUCountPending");
    const char rest[] = "\xac" "A";
    byteCursor = rest;
    ucnv_toUnicode_nid_postfix(utf8, &unitCursor, units + 4, &byteCursor, rest + 2, nullptr, 1, &error);
    ExpectInt(error, Success, "ucnv_toUnicode completion");
    ExpectInt(unitCursor - units, 2, "ucnv_toUnicode completion length");
    Expect(units[0] == 0x20ac && units[1] == u'A', "ucnv_toUnicode completion units");
    byteCursor = partial;
    ucnv_toUnicode_nid_postfix(utf8, &unitCursor, units + 4, &byteCursor, partial + 2, nullptr, 0, &error);
    ucnv_resetToUnicode_nid_postfix(utf8);
    ExpectInt(ucnv_toUCountPending_nid_postfix(utf8, &error), 0, "ucnv_toUCountPending after reset");

    const char whole[] = "A\xe2\x82\xac" "B";
    byteCursor = whole;
    unitCursor = units;
    std::int32_t offsets[4] = {-9, -9, -9, -9};
    ucnv_toUnicode_nid_postfix(utf8, &unitCursor, units + 4, &byteCursor, whole + 5, offsets, 1, &error);
    ExpectInt(error, Success, "ucnv_toUnicode offsets status");
    ExpectInt(unitCursor - units, 3, "ucnv_toUnicode offsets length");
    Expect(offsets[0] == 0 && offsets[1] == 1 && offsets[2] == 4 && offsets[3] == -9, "ucnv_toUnicode offsets");

    const char sequence[] = "\xf0\x9f\x98\x80" "A";
    byteCursor = sequence;
    ExpectInt(ucnv_getNextUChar_nid_postfix(utf8, &byteCursor, sequence + 5, &error), 0x1f600, "ucnv_getNextUChar supplementary");
    ExpectInt(ucnv_getNextUChar_nid_postfix(utf8, &byteCursor, sequence + 5, &error), u'A', "ucnv_getNextUChar ASCII");
    ExpectInt(error, Success, "ucnv_getNextUChar status");
    ExpectInt(ucnv_getNextUChar_nid_postfix(utf8, &byteCursor, sequence + 5, &error), 0xffff, "ucnv_getNextUChar end");
    ExpectInt(error, IndexOutOfBounds, "ucnv_getNextUChar end status");
    ucnv_close_nid_postfix(utf8);
}

void TestConvert() {
    char target[16] = {};
    std::int32_t error = Success;
    ExpectInt(ucnv_convert_nid_postfix("UTF-16BE", "UTF-8", target, 16, "A\xe2\x82\xac", -1, &error), 4, "ucnv_convert length");
    ExpectInt(error, Success, "ucnv_convert status");
    ExpectBytes(target, "\x00\x41\x20\xac\x00", 5, "ucnv_convert bytes");
    error = Success;
    ExpectInt(ucnv_convert_nid_postfix("UTF-16BE", "UTF-8", nullptr, 0, "A\xe2\x82\xac", -1, &error), 4, "ucnv_convert preflight");
    ExpectInt(error, BufferOverflow, "ucnv_convert preflight status");
    error = Success;
    ExpectInt(ucnv_convert_nid_postfix(nullptr, nullptr, nullptr, 0, "", -1, &error), 0, "ucnv_convert empty");
    ExpectInt(error, NotTerminated, "ucnv_convert empty status");
    error = Success;
    ExpectInt(ucnv_convert_nid_postfix(nullptr, "", target, 16, "a", 1, &error), 0, "ucnv_convert bad source name");
    ExpectInt(error, IllegalArgument, "ucnv_convert bad source name status");

    auto* utf8 = Open("UTF-8");
    error = Success;
    ExpectInt(ucnv_fromAlgorithmic_nid_postfix(utf8, Utf16BigEndianType, target, 16, "\x00\x41\x20\xac", 4, &error), 4,
              "ucnv_fromAlgorithmic length");
    ExpectBytes(target, "A\xe2\x82\xac\x00", 5, "ucnv_fromAlgorithmic bytes");
    error = Success;
    ExpectInt(ucnv_toAlgorithmic_nid_postfix(Utf16BigEndianType, utf8, target, 16, "A", 1, &error), 2, "ucnv_toAlgorithmic length");
    ExpectBytes(target, "\x00\x41\x00", 3, "ucnv_toAlgorithmic bytes");
    error = Success;
    ExpectInt(ucnv_fromAlgorithmic_nid_postfix(utf8, 99, target, 16, "A", 1, &error), 0, "ucnv_fromAlgorithmic bad type");
    ExpectInt(error, IllegalArgument, "ucnv_fromAlgorithmic bad type status");
    error = Success;
    ExpectInt(ucnv_toAlgorithmic_nid_postfix(-1, utf8, target, 16, "A", 1, &error), 0, "ucnv_toAlgorithmic bad type");
    ExpectInt(error, IllegalArgument, "ucnv_toAlgorithmic bad type status");

    auto* utf16 = Open("UTF-16LE");
    const char source[] = "A\xe2\x82\xac";
    const char* sourceCursor = source;
    char output[8] = {};
    char* outputCursor = output;
    error = Success;
    ucnv_convertEx_nid_postfix(utf16, utf8, &outputCursor, output + 8, &sourceCursor, source + 4, nullptr, nullptr, nullptr, nullptr, 1, 1,
                               &error);
    ExpectInt(error, Success, "ucnv_convertEx status");
    ExpectInt(outputCursor - output, 4, "ucnv_convertEx length");
    ExpectBytes(output, "\x41\x00\xac\x20", 4, "ucnv_convertEx bytes");
    char16_t pivot[4] = {};
    char16_t* pivotSource = pivot;
    char16_t* pivotTarget = pivot;
    sourceCursor = source;
    outputCursor = output;
    ucnv_convertEx_nid_postfix(utf16, utf8, &outputCursor, output + 8, &sourceCursor, source + 4, pivot, &pivotSource, &pivotTarget, pivot,
                               1, 1, &error);
    ExpectInt(error, IllegalArgument, "ucnv_convertEx empty pivot");
    ucnv_close_nid_postfix(utf16);
    ucnv_close_nid_postfix(utf8);
}

void TestInaccessible() {
    auto* const bad = reinterpret_cast<std::int32_t*>(std::uintptr_t{0x10});
    auto* const badName = reinterpret_cast<const char*>(bad);
    auto* const badUnits = reinterpret_cast<char16_t*>(bad);
    auto* const badLength = reinterpret_cast<std::int8_t*>(bad);
    auto* converter = Open("ISO-8859-1");
    std::int32_t error = Success;
    char bytes[8] = {};
    char16_t units[8] = {};
    std::int8_t length = 8;
    const auto faults = [](auto call, const char* what) { ExpectThrow<std::runtime_error>(call, what); };

    faults([&] { ucnv_open_nid_postfix("UTF-8", bad); }, "ucnv_open status");
    faults([&] { ucnv_open_nid_postfix(badName, &error); }, "ucnv_open name");
    faults([&] { ucnv_openU_nid_postfix(u"UTF-8", bad); }, "ucnv_openU status");
    faults([&] { ucnv_openU_nid_postfix(badUnits, &error); }, "ucnv_openU name");
    faults([&] { ucnv_getName_nid_postfix(converter, bad); }, "ucnv_getName status");
    faults([&] { ucnv_isFixedWidth_nid_postfix(converter, bad); }, "ucnv_isFixedWidth status");
    faults([&] { ucnv_getCCSID_nid_postfix(converter, bad); }, "ucnv_getCCSID status");
    faults([&] { ucnv_getPlatform_nid_postfix(converter, bad); }, "ucnv_getPlatform status");
    faults([&] { ucnv_getSubstChars_nid_postfix(converter, bytes, badLength, &error); }, "ucnv_getSubstChars length");
    faults([&] { ucnv_getSubstChars_nid_postfix(converter, reinterpret_cast<char*>(bad), &length, &error); }, "ucnv_getSubstChars bytes");
    faults([&] { ucnv_setSubstChars_nid_postfix(converter, badName, 1, &error); }, "ucnv_setSubstChars bytes");
    faults([&] { ucnv_setSubstString_nid_postfix(converter, u"?", 1, bad); }, "ucnv_setSubstString status");
    faults([&] { ucnv_getInvalidChars_nid_postfix(converter, bytes, badLength, &error); }, "ucnv_getInvalidChars length");
    faults([&] { ucnv_getInvalidUChars_nid_postfix(converter, units, badLength, &error); }, "ucnv_getInvalidUChars length");
    faults([&] { ucnv_fromUCountPending_nid_postfix(converter, bad); }, "ucnv_fromUCountPending status");
    faults([&] { ucnv_toUCountPending_nid_postfix(converter, bad); }, "ucnv_toUCountPending status");
    faults([&] { ucnv_fromUChars_nid_postfix(converter, bytes, 8, u"a", 1, bad); }, "ucnv_fromUChars status");
    faults([&] { ucnv_toUChars_nid_postfix(converter, units, 8, "a", 1, bad); }, "ucnv_toUChars status");
    faults([&] { ucnv_convert_nid_postfix("UTF-8", badName, bytes, 8, "a", 1, &error); }, "ucnv_convert source name");
    faults([&] { ucnv_convert_nid_postfix(badName, "UTF-8", bytes, 8, "a", 1, &error); }, "ucnv_convert target name");
    faults([&] { ucnv_convert_nid_postfix("UTF-8", "UTF-8", bytes, 8, badName, -1, &error); }, "ucnv_convert terminated source");
    faults([&] { ucnv_toAlgorithmic_nid_postfix(Utf8Type, converter, bytes, 8, "a", 1, bad); }, "ucnv_toAlgorithmic status");
    faults([&] { ucnv_fromAlgorithmic_nid_postfix(converter, Utf8Type, bytes, 8, "a", 1, bad); }, "ucnv_fromAlgorithmic status");
    ExpectInt(error, Success, "faults leave the status");
    ExpectInt(length, 8, "a faulting ucnv_getSubstChars leaves the length");
    ExpectInt(ucnv_convert_nid_postfix(badName, badName, bytes, 8, "", 0, &error), 0, "an empty source reads no name");
    ExpectInt(error, Success, "an empty source status");

    GuardedBuffer text;
    auto* const name = text.At(6);
    std::memcpy(name, "UTF-8", 6);
    auto* opened = ucnv_open_nid_postfix(reinterpret_cast<const char*>(name), &error);
    Expect(opened != nullptr && error == Success, "a name before a guard page");
    ucnv_close_nid_postfix(opened);
    auto* const wide = text.At<char16_t>(6);
    std::memcpy(wide, u"UTF-8", 12);
    opened = ucnv_openU_nid_postfix(wide, &error);
    Expect(opened != nullptr && error == Success, "a wide name before a guard page");
    ucnv_close_nid_postfix(opened);
    const std::u16string longName(60, u'a');
    std::memcpy(text.At<char16_t>(60), longName.data(), 120);
    Expect(ucnv_openU_nid_postfix(text.At<char16_t>(60), &error) == nullptr, "a long wide name before a guard page");
    ExpectInt(error, IllegalArgument, "a long wide name status");
    auto* const narrow = text.At<char>(60);
    std::memset(narrow, 'a', 60);
    error = Success;
    Expect(ucnv_open_nid_postfix(narrow, &error) == nullptr, "a long name before a guard page");
    ExpectInt(error, IllegalArgument, "a long name status");
    error = Success;
    Expect(ucnv_createConverter_nid_postfix(nullptr, narrow, &error) == nullptr, "a long created name before a guard page");
    ExpectInt(error, IllegalArgument, "a long created name status");
    error = Success;
    ExpectInt(ucnv_convert_nid_postfix("UTF-8", narrow, bytes, 8, "a", 1, &error), 0, "a long source name before a guard page");
    ExpectInt(error, IllegalArgument, "a long source name status");
    error = Success;
    faults([&] { ucnv_open_nid_postfix(narrow + 1, &error); }, "ucnv_open name reaching a guard page");
    std::memcpy(text.At<char>(16), "UTF-7,version=1", 16);
    opened = ucnv_open_nid_postfix(text.At<char>(16), &error);
    Expect(opened != nullptr && error == Success, "a name with options before a guard page");
    ucnv_close_nid_postfix(opened);

    ucnv_getInvalidChars_nid_postfix(converter, nullptr, badLength, &error);
    ExpectInt(error, IllegalArgument, "a null buffer is rejected before the length is read");
    error = Success;
    ucnv_getInvalidUChars_nid_postfix(nullptr, units, badLength, &error);
    ExpectInt(error, IllegalArgument, "a null converter is rejected before the length is read");
    error = Success;

    GuardedBuffer control;
    auto* const status = control.At<std::int32_t>(1);
    *status = Success;
    control.ReadOnly();
    Expect(std::strcmp(ucnv_getName_nid_postfix(converter, status), "ISO-8859-1") == 0, "an unchanged status is not written");
    faults([&] { ucnv_fromUChars_nid_postfix(converter, bytes, 1, u"abc", 3, status); }, "a changed read-only status");
    ucnv_close_nid_postfix(converter);
}

}

int main() {
    TestCloneStorage();
    TestCloneGuards();
    TestCloneState();
    TestCloneCallbacks();
    TestCloneFailure();
    TestOpen();
    TestUnsupported();
    TestCreate();
#ifdef __linux__
    TestCreateWithoutMemory();
#endif
    TestToUChars();
    TestFromUChars();
    TestSubstitution();
    TestStreaming();
    TestConvert();
    TestInaccessible();
    return 0;
}
