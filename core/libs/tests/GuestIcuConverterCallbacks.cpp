#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "unicode/ucnv.h"
#include "ucnv_bld.h"
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string_view>
#include <type_traits>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

#undef ucnv_setFromUCallBack
#undef ucnv_setToUCallBack
#undef ucnv_cbFromUWriteBytes

namespace {

std::array<std::uintptr_t, 5> expectedWrites{};
std::uint32_t observedWrites = 0;

void ObserveHostWrite(std::uintptr_t address, std::size_t bytes) {
    for (std::size_t index = 0; index < expectedWrites.size(); ++index)
        if (bytes && address == expectedWrites[index]) observedWrites |= 1u << index;
    errno = EIO;
}

static_assert(std::is_same_v<decltype(&ucnv_setFromUCallBack),
                             void (APS5_VABI*)(UConverter*, Icu::ConverterFromUCallback, const void*,
                                               Icu::ConverterFromUCallback*, const void**, std::int32_t*)>);
static_assert(std::is_same_v<decltype(&ucnv_setToUCallBack),
                             void (APS5_VABI*)(UConverter*, Icu::ConverterToUCallback, const void*,
                                               Icu::ConverterToUCallback*, const void**, std::int32_t*)>);

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "ICU converter callbacks: %s\n", message);
    std::abort();
}

template<class TCall>
bool Rejects(TCall call) {
    try {
        call();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

template<class TCall>
void CheckError(TCall call, std::int32_t initial, bool cleared) {
    std::array<std::int32_t, 3> storage{0x13579bdf, initial, 0x2468ace0};
    errno = 73;
    call(&storage[1]);
    Require(storage[1] == (cleared ? 0 : initial), "error policy result");
    Require(storage.front() == 0x13579bdf && storage.back() == 0x2468ace0, "error write stays within one int32");
    Require(errno == 73, "callback preserves errno");
}

struct PointCase {
    std::int32_t point;
    bool ignorable;
};

constexpr PointCase Points[]{
    {INT32_MIN, false}, {-1, false}, {0, false}, {0x41, false},
    {0xac, false}, {0xad, true}, {0xae, false},
    {0x34e, false}, {0x34f, true}, {0x350, false},
    {0x61b, false}, {0x61c, true}, {0x61d, false},
    {0x115e, false}, {0x115f, true}, {0x1160, true}, {0x1161, false},
    {0x17b3, false}, {0x17b4, true}, {0x17b5, true}, {0x17b6, false},
    {0x180a, false}, {0x180b, true}, {0x180e, true}, {0x180f, true}, {0x1810, false},
    {0x200a, false}, {0x200b, true}, {0x200f, true}, {0x2010, false},
    {0x2029, false}, {0x202a, true}, {0x202e, true}, {0x202f, false},
    {0x205f, false}, {0x2060, true}, {0x206f, true}, {0x2070, false},
    {0x3163, false}, {0x3164, true}, {0x3165, false},
    {0xd800, false}, {0xdfff, false},
    {0xfdff, false}, {0xfe00, true}, {0xfe0f, true}, {0xfe10, false},
    {0xfefe, false}, {0xfeff, true}, {0xff00, false},
    {0xff9f, false}, {0xffa0, true}, {0xffa1, false},
    {0xffef, false}, {0xfff0, true}, {0xfff8, true}, {0xfff9, false},
    {0x1bc9f, false}, {0x1bca0, true}, {0x1bca3, true}, {0x1bca4, false},
    {0x1d172, false}, {0x1d173, true}, {0x1d17a, true}, {0x1d17b, false},
    {0xdffff, false}, {0xe0000, true}, {0xe0fff, true}, {0xe1000, false},
    {0x10ffff, false}, {0x110000, false}, {INT32_MAX, false}
};

void PolicyMatrix() {
    const std::array<char, 4> contextBytes{'i', 'x', 0, 'I'};
    const std::array<const void*, 5> contexts{nullptr, &contextBytes[0], &contextBytes[1], &contextBytes[2], &contextBytes[3]};
    constexpr bool skipPolicy[5][8]{
        {true, true, true, false, false, false, false, false},
        {true, false, false, false, false, false, false, false},
        {false, false, false, false, false, false, false, false},
        {false, false, false, false, false, false, false, false},
        {false, false, false, false, false, false, false, false}
    };
    std::array<std::uint8_t, 64> arguments;
    arguments.fill(0x5a);
    const std::array<char16_t, 3> units{0xd800, 0, 0xbeef};
    const std::array<char, 3> bytes{static_cast<char>(0xff), 0, 'Z'};
    for (std::int32_t reason = 0; reason <= 7; ++reason) {
        for (std::size_t context = 0; context < contexts.size(); ++context) {
            for (const auto& point : Points) {
                const bool stopClears = reason == 0 && point.ignorable;
                const bool skipClears = stopClears || skipPolicy[context][reason];
                const auto stop = [&](std::int32_t* error) {
                    UCNV_FROM_U_CALLBACK_STOP_nid_postfix(contexts[context], reinterpret_cast<Icu::ConverterFromUnicodeArgs*>(arguments.data()), units.data(), INT32_MIN, point.point, reason, error);
                };
                const auto skip = [&](std::int32_t* error) {
                    UCNV_FROM_U_CALLBACK_SKIP_nid_postfix(contexts[context], reinterpret_cast<Icu::ConverterFromUnicodeArgs*>(arguments.data()), units.data(), INT32_MAX, point.point, reason, error);
                };
                for (std::int32_t initial : {0, 10, 12, -128, INT32_MIN, INT32_MAX}) {
                    CheckError(stop, initial, stopClears);
                    CheckError(skip, initial, skipClears);
                }
                Require(Rejects([&] { stop(nullptr); }) == stopClears, "FROM STOP only requires an error pointer when writing");
                Require(Rejects([&] { skip(nullptr); }) == skipClears, "FROM SKIP only requires an error pointer when writing");
            }
            const auto stop = [&](std::int32_t* error) {
                UCNV_TO_U_CALLBACK_STOP_nid_postfix(contexts[context], reinterpret_cast<Icu::ConverterToUnicodeArgs*>(arguments.data()), bytes.data(), INT32_MAX, reason, error);
            };
            const auto skip = [&](std::int32_t* error) {
                UCNV_TO_U_CALLBACK_SKIP_nid_postfix(contexts[context], reinterpret_cast<Icu::ConverterToUnicodeArgs*>(arguments.data()), bytes.data(), INT32_MIN, reason, error);
            };
            for (std::int32_t initial : {0, 10, 12, -128, INT32_MIN, INT32_MAX}) {
                CheckError(stop, initial, false);
                CheckError(skip, initial, skipPolicy[context][reason]);
            }
            Require(!Rejects([&] { stop(nullptr); }), "TO STOP never requires an error pointer");
            Require(Rejects([&] { skip(nullptr); }) == skipPolicy[context][reason], "TO SKIP only requires an error pointer when writing");
        }
    }
    for (auto byte : arguments) Require(byte == 0x5a, "converter argument storage is untouched");
    Require(units == std::array<char16_t, 3>{0xd800, 0, 0xbeef}, "UTF-16 input is untouched");
    Require(bytes == std::array<char, 3>{static_cast<char>(0xff), 0, 'Z'}, "byte input is untouched");
    Require(contextBytes == std::array<char, 4>{'i', 'x', 0, 'I'}, "context is untouched");
}

void IgnoredPointers() {
    const auto* unused = reinterpret_cast<const void*>(std::uintptr_t{1});
    auto* from = reinterpret_cast<Icu::ConverterFromUnicodeArgs*>(std::uintptr_t{1});
    auto* to = reinterpret_cast<Icu::ConverterToUnicodeArgs*>(std::uintptr_t{1});
    auto* error = reinterpret_cast<std::int32_t*>(std::uintptr_t{1});
    const auto* units = reinterpret_cast<const char16_t*>(std::uintptr_t{1});
    const auto* bytes = reinterpret_cast<const char*>(std::uintptr_t{1});
    for (std::int32_t reason = 3; reason <= 7; ++reason) {
        UCNV_FROM_U_CALLBACK_STOP_nid_postfix(unused, from, units, -1, 0xad, reason, error);
        UCNV_FROM_U_CALLBACK_SKIP_nid_postfix(unused, from, units, -1, 0xad, reason, error);
        UCNV_TO_U_CALLBACK_STOP_nid_postfix(unused, to, bytes, -1, reason, error);
        UCNV_TO_U_CALLBACK_SKIP_nid_postfix(unused, to, bytes, -1, reason, error);
    }
    for (std::int32_t reason = 0; reason <= 2; ++reason)
        UCNV_TO_U_CALLBACK_STOP_nid_postfix(unused, to, bytes, -1, reason, error);
    UCNV_FROM_U_CALLBACK_STOP_nid_postfix(unused, from, units, -1, 0x41, 0, error);
    std::int32_t status = 10;
    UCNV_FROM_U_CALLBACK_STOP_nid_postfix(unused, from, units, -1, 0xad, 0, &status);
    Require(status == 0, "FROM STOP default-ignorable handling does not read context or converter state");
    status = 10;
    UCNV_FROM_U_CALLBACK_SKIP_nid_postfix(unused, from, units, -1, 0xad, 0, &status);
    Require(status == 0, "FROM SKIP default-ignorable handling precedes context access");
    status = 12;
    UCNV_FROM_U_CALLBACK_SKIP_nid_postfix(nullptr, nullptr, nullptr, 0, 0x41, 1, &status);
    Require(status == 0, "FROM SKIP accepts unused null conversion pointers");
    status = 12;
    UCNV_TO_U_CALLBACK_SKIP_nid_postfix(nullptr, nullptr, nullptr, 0, 1, &status);
    Require(status == 0, "TO SKIP accepts unused null conversion pointers");
}

template<class TCall>
void RequireFault(TCall call, const char* message) {
    errno = 71;
    try {
        call();
    } catch (const GuestFaultError&) {
        Require(errno == 71, message);
        return;
    }
    Require(false, message);
}

void InaccessiblePointers() {
    const auto* badContext = reinterpret_cast<const void*>(std::uintptr_t{0x10});
    auto* badError = reinterpret_cast<std::int32_t*>(std::uintptr_t{0x10});
    std::int32_t status = 10;
    RequireFault([&] { UCNV_FROM_U_CALLBACK_STOP_nid_postfix(nullptr, nullptr, nullptr, 0, 0xad, 0, badError); }, "FROM STOP faults on an unwritable error");
    RequireFault([&] { UCNV_FROM_U_CALLBACK_SKIP_nid_postfix(nullptr, nullptr, nullptr, 0, 0x41, 1, badError); }, "FROM SKIP faults on an unwritable error");
    RequireFault([&] { UCNV_TO_U_CALLBACK_SKIP_nid_postfix(nullptr, nullptr, nullptr, 0, 1, badError); }, "TO SKIP faults on an unwritable error");
    RequireFault([&] { UCNV_FROM_U_CALLBACK_SKIP_nid_postfix(badContext, nullptr, nullptr, 0, 0x41, 1, &status); }, "FROM SKIP faults on an unreadable context");
    RequireFault([&] { UCNV_TO_U_CALLBACK_SKIP_nid_postfix(badContext, nullptr, nullptr, 0, 1, &status); }, "TO SKIP faults on an unreadable context");
    Require(status == 10, "an unreadable context leaves the error");
}

void InvalidReasons() {
    const auto* unused = reinterpret_cast<const void*>(std::uintptr_t{1});
    std::int32_t status = 10;
    for (std::int32_t reason : {INT32_MIN, -1, 8, INT32_MAX}) {
        Require(Rejects([&] { UCNV_FROM_U_CALLBACK_STOP_nid_postfix(unused, nullptr, nullptr, 0, 0xad, reason, &status); }), "FROM STOP rejects values outside the enum range");
        Require(Rejects([&] { UCNV_FROM_U_CALLBACK_SKIP_nid_postfix(unused, nullptr, nullptr, 0, 0xad, reason, &status); }), "FROM SKIP rejects values outside the enum range");
        Require(Rejects([&] { UCNV_TO_U_CALLBACK_STOP_nid_postfix(unused, nullptr, nullptr, 0, reason, &status); }), "TO STOP rejects values outside the enum range");
        Require(Rejects([&] { UCNV_TO_U_CALLBACK_SKIP_nid_postfix(unused, nullptr, nullptr, 0, reason, &status); }), "TO SKIP rejects values outside the enum range");
        Require(status == 10, "invalid reasons preserve the error");
    }
}

void ReplacementCallbacks() {
    const auto* unused = reinterpret_cast<const void*>(std::uintptr_t{1});
    auto* from = reinterpret_cast<Icu::ConverterFromUnicodeArgs*>(std::uintptr_t{1});
    auto* to = reinterpret_cast<Icu::ConverterToUnicodeArgs*>(std::uintptr_t{1});
    const auto* units = reinterpret_cast<const char16_t*>(std::uintptr_t{1});
    const auto* bytes = reinterpret_cast<const char*>(std::uintptr_t{1});
    for (std::int32_t reason = 3; reason <= 7; ++reason) {
        std::int32_t status = 12;
        UCNV_FROM_U_CALLBACK_SUBSTITUTE_nid_postfix(unused, from, units, -1, 0x41, reason, &status);
        UCNV_FROM_U_CALLBACK_ESCAPE_nid_postfix(unused, from, units, -1, 0x41, reason, &status);
        UCNV_TO_U_CALLBACK_SUBSTITUTE_nid_postfix(unused, to, bytes, -1, reason, &status);
        UCNV_TO_U_CALLBACK_ESCAPE_nid_postfix(unused, to, bytes, -1, reason, &status);
        Require(status == 12, "reset, close and clone calls leave the error untouched");
    }
    std::int32_t status = 10;
    UCNV_FROM_U_CALLBACK_SUBSTITUTE_nid_postfix(unused, from, units, -1, 0xad, 0, &status);
    Require(status == 0, "FROM SUBSTITUTE clears default-ignorable unassigned code points");
    status = 10;
    UCNV_FROM_U_CALLBACK_ESCAPE_nid_postfix(unused, from, units, -1, 0xad, 0, &status);
    Require(status == 0, "FROM ESCAPE clears default-ignorable unassigned code points");
    Require(Rejects([&] { UCNV_FROM_U_CALLBACK_SUBSTITUTE_nid_postfix(unused, from, units, -1, 0x41, 3, nullptr); }), "FROM SUBSTITUTE requires an error pointer");
    Require(Rejects([&] { UCNV_FROM_U_CALLBACK_SUBSTITUTE_nid_postfix(unused, nullptr, units, -1, 0x41, 3, &status); }), "FROM SUBSTITUTE requires converter arguments");
    Require(Rejects([&] { UCNV_FROM_U_CALLBACK_ESCAPE_nid_postfix(unused, from, nullptr, 1, 0x41, 3, &status); }), "FROM ESCAPE requires code units when given a length");
    Require(Rejects([&] { UCNV_TO_U_CALLBACK_SUBSTITUTE_nid_postfix(unused, to, bytes, -1, 3, nullptr); }), "TO SUBSTITUTE requires an error pointer");
    Require(Rejects([&] { UCNV_TO_U_CALLBACK_ESCAPE_nid_postfix(unused, nullptr, bytes, -1, 3, &status); }), "TO ESCAPE requires converter arguments");
    status = 10;
    for (std::int32_t reason : {INT32_MIN, -1, 8, INT32_MAX}) {
        Require(Rejects([&] { UCNV_FROM_U_CALLBACK_SUBSTITUTE_nid_postfix(unused, nullptr, nullptr, 0, 0xad, reason, &status); }), "FROM SUBSTITUTE rejects values outside the enum range");
        Require(Rejects([&] { UCNV_FROM_U_CALLBACK_ESCAPE_nid_postfix(unused, nullptr, nullptr, 0, 0xad, reason, &status); }), "FROM ESCAPE rejects values outside the enum range");
        Require(Rejects([&] { UCNV_TO_U_CALLBACK_SUBSTITUTE_nid_postfix(unused, nullptr, nullptr, 0, reason, &status); }), "TO SUBSTITUTE rejects values outside the enum range");
        Require(Rejects([&] { UCNV_TO_U_CALLBACK_ESCAPE_nid_postfix(unused, nullptr, nullptr, 0, reason, &status); }), "TO ESCAPE rejects values outside the enum range");
    }
    Require(status == 10, "invalid replacement reasons preserve the error");
}

void WriteBytes() {
    std::array<char, 8> target{'L', 'x', 'x', 'x', 'x', 'x', 'x', 'R'};
    std::array<std::int32_t, 8> offsets{11, 12, 13, 14, 15, 16, 17, 18};
    const std::array<char, 4> source{'a', '\0', static_cast<char>(0xff), 'z'};
    UConverterFromUnicodeArgs arguments{};
    arguments.size = sizeof(arguments);
    arguments.target = target.data() + 2;
    arguments.targetLimit = target.data() + 6;
    arguments.offsets = offsets.data() + 2;
    std::int32_t error = U_ZERO_ERROR;
    errno = 73;
    ucnv_cbFromUWriteBytes(reinterpret_cast<Icu::ConverterFromUnicodeArgs*>(&arguments), source.data(), 4, -19, &error);
    Require(error == U_ZERO_ERROR, "byte writer success status");
    Require(arguments.target == target.data() + 6, "byte writer advances target");
    Require(arguments.offsets == offsets.data() + 6, "byte writer advances offsets");
    Require(target == std::array<char, 8>{'L', 'x', 'a', '\0', static_cast<char>(0xff), 'z', 'x', 'R'}, "byte writer output and guards");
    Require(offsets == std::array<std::int32_t, 8>{11, 12, -19, -19, -19, -19, 17, 18}, "byte writer offsets and guards");
    Require(source == std::array<char, 4>{'a', '\0', static_cast<char>(0xff), 'z'}, "byte writer preserves source");
    Require(errno == 73, "byte writer preserves errno");

    UConverter converter{};
    target = {'L', 'x', 'x', 'x', 'x', 'x', 'x', 'R'};
    offsets = {11, 12, 13, 14, 15, 16, 17, 18};
    arguments.converter = &converter;
    arguments.target = target.data() + 2;
    arguments.targetLimit = target.data() + 4;
    arguments.offsets = offsets.data() + 2;
    error = U_ZERO_ERROR;
    expectedWrites = {reinterpret_cast<std::uintptr_t>(&arguments),
                      reinterpret_cast<std::uintptr_t>(arguments.target),
                      reinterpret_cast<std::uintptr_t>(arguments.offsets),
                      reinterpret_cast<std::uintptr_t>(&converter),
                      reinterpret_cast<std::uintptr_t>(&error)};
    observedWrites = 0;
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(ObserveHostWrite);
    errno = 73;
    ucnv_cbFromUWriteBytes(reinterpret_cast<Icu::ConverterFromUnicodeArgs*>(&arguments), source.data(), 4, 23, &error);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    Require(observedWrites == 31, "byte writer guards every native output");
    Require(errno == 73, "byte writer preserves errno across write-watch hooks");
    Require(error == U_BUFFER_OVERFLOW_ERROR, "byte writer overflow status");
    Require(arguments.target == target.data() + 4 && arguments.offsets == offsets.data() + 4, "byte writer overflow advances output pointers");
    Require(target == std::array<char, 8>{'L', 'x', 'a', '\0', 'x', 'x', 'x', 'R'}, "byte writer overflow target and guards");
    Require(offsets == std::array<std::int32_t, 8>{11, 12, 23, 23, 15, 16, 17, 18}, "byte writer overflow offsets and guards");
    Require(converter.charErrorBufferLength == 2 && converter.charErrorBuffer[0] == 0xff && converter.charErrorBuffer[1] == 'z', "byte writer overflow buffer");

    constexpr auto capacity = sizeof(converter.charErrorBuffer);
    std::array<char, capacity + 2> boundarySource{};
    boundarySource.fill('b');
    arguments.target = target.data() + 2;
    arguments.targetLimit = arguments.target + 1;
    arguments.offsets = offsets.data() + 2;
    const auto beforeTarget = target;
    const auto beforeOffsets = offsets;
    error = U_ZERO_ERROR;
    Require(Rejects([&] {
        ucnv_cbFromUWriteBytes(reinterpret_cast<Icu::ConverterFromUnicodeArgs*>(&arguments), boundarySource.data(),
                             static_cast<std::int32_t>(boundarySource.size()), 9, &error);
    }), "byte writer rejects overflow beyond converter capacity");
    Require(target == beforeTarget && offsets == beforeOffsets && error == U_ZERO_ERROR &&
            converter.charErrorBufferLength == 2 && arguments.target == target.data() + 2 &&
            arguments.offsets == offsets.data() + 2, "capacity rejection preserves callback state");
    ucnv_cbFromUWriteBytes(reinterpret_cast<Icu::ConverterFromUnicodeArgs*>(&arguments), boundarySource.data(),
                         static_cast<std::int32_t>(capacity + 1), 9, &error);
    Require(error == U_BUFFER_OVERFLOW_ERROR && converter.charErrorBufferLength == capacity &&
            converter.charErrorBuffer[capacity - 1] == 'b', "byte writer accepts exact overflow capacity");

    arguments.converter = reinterpret_cast<UConverter*>(std::uintptr_t{1});
    arguments.target = target.data() + 4;
    arguments.targetLimit = target.data() + 4;
    arguments.offsets = nullptr;
    error = U_ZERO_ERROR;
    ucnv_cbFromUWriteBytes(reinterpret_cast<Icu::ConverterFromUnicodeArgs*>(&arguments), reinterpret_cast<const char*>(std::uintptr_t{1}), 0, INT32_MIN, &error);
    Require(error == U_ZERO_ERROR && arguments.target == target.data() + 4, "byte writer zero length no access");
    ucnv_cbFromUWriteBytes(reinterpret_cast<Icu::ConverterFromUnicodeArgs*>(&arguments), reinterpret_cast<const char*>(std::uintptr_t{1}), -1, INT32_MAX, &error);
    Require(error == U_ZERO_ERROR && arguments.target == target.data() + 4, "byte writer negative length no access");

    error = U_ILLEGAL_ARGUMENT_ERROR;
    errno = 91;
    ucnv_cbFromUWriteBytes(reinterpret_cast<Icu::ConverterFromUnicodeArgs*>(std::uintptr_t{1}), reinterpret_cast<const char*>(std::uintptr_t{1}), INT32_MAX, INT32_MIN, &error);
    Require(error == U_ILLEGAL_ARGUMENT_ERROR && errno == 91, "byte writer prefailed no access");
    ucnv_cbFromUWriteBytes(nullptr, nullptr, INT32_MAX, INT32_MIN, &error);
    Require(error == U_ILLEGAL_ARGUMENT_ERROR && errno == 91, "byte writer prefailed null arguments");

    Require(Rejects([] { ucnv_cbFromUWriteBytes(nullptr, nullptr, 0, 0, nullptr); }), "byte writer rejects null status");
    error = U_ZERO_ERROR;
    Require(Rejects([&] { ucnv_cbFromUWriteBytes(nullptr, nullptr, 0, 0, &error); }), "byte writer rejects null arguments");
    error = U_USING_DEFAULT_WARNING;
    Require(Rejects([&] { ucnv_cbFromUWriteBytes(nullptr, nullptr, 0, 0, &error); }), "byte writer checks arguments on warning status");
    Require(error == U_USING_DEFAULT_WARNING, "byte writer rejected arguments preserve warning");
}

void SetterArguments() {
    std::int32_t error = 0;
    const void* context = reinterpret_cast<const void*>(std::uintptr_t{0x1234});
    auto fromAction = UCNV_FROM_U_CALLBACK_SKIP_nid_postfix;
    auto toAction = UCNV_TO_U_CALLBACK_SKIP_nid_postfix;
    ucnv_setFromUCallBack(nullptr, UCNV_FROM_U_CALLBACK_STOP_nid_postfix, context, &fromAction, &context, &error);
    Require(error == 1, "FROM setter rejects a null converter");
    Require(fromAction == UCNV_FROM_U_CALLBACK_SKIP_nid_postfix, "FROM setter leaves old action untouched on error");
    Require(context == reinterpret_cast<const void*>(std::uintptr_t{0x1234}), "FROM setter leaves old context untouched on error");

    error = 4;
    ucnv_setToUCallBack(nullptr, UCNV_TO_U_CALLBACK_STOP_nid_postfix, context, &toAction, &context, &error);
    Require(error == 4, "TO setter honors a pre-failed status");
    Require(toAction == UCNV_TO_U_CALLBACK_SKIP_nid_postfix, "TO setter leaves old action untouched on pre-failed status");
    Require(context == reinterpret_cast<const void*>(std::uintptr_t{0x1234}), "TO setter leaves old context untouched on pre-failed status");
}

int fromCalls = 0;

void APS5_VABI CountingSkip(const void* context, Icu::ConverterFromUnicodeArgs*, const char16_t*, std::int32_t,
                            std::int32_t codePoint, std::int32_t reason, std::int32_t* error) {
    if (context != &fromCalls || reason > 2) return;
    Require(codePoint == 0xd800 && reason == 1, "guest FROM callback sees the lone surrogate");
    ++fromCalls;
    *error = 0;
}

void SetterRoundTrip() {
    std::int32_t error = 0;
    UConverter* converter = u_getDefaultConverter_nid_postfix(&error);
    Require(error == 0 && converter, "default converter opens");
    Icu::ConverterFromUCallback fromAction = nullptr;
    Icu::ConverterToUCallback toAction = nullptr;
    const void* context = &error;
    const char* first = "first";
    const void* reset = &toAction;

    ucnv_setFromUCallBack(converter, UCNV_FROM_U_CALLBACK_SKIP_nid_postfix, first, &fromAction, &context, &error);
    Require(error == 0 && fromAction && !context, "FROM default pair");
    ucnv_setFromUCallBack(converter, CountingSkip, &fromCalls, &fromAction, &context, &error);
    Require(error == 0 && fromAction == UCNV_FROM_U_CALLBACK_SKIP_nid_postfix && context == first, "FROM replaced pair");
    char output[8]{};
    UErrorCode converted = U_ZERO_ERROR;
    constexpr char16_t input[]{u'a', 0xd800, u'b'};
    Require(ucnv_fromUChars(converter, output, sizeof(output), input, 3, &converted) == 2 && U_SUCCESS(converted),
            "guest FROM callback skips");
    Require(fromCalls == 1 && std::string_view(output) == "ab", "guest FROM callback runs once");
    ucnv_setFromUCallBack(converter, UCNV_FROM_U_CALLBACK_STOP_nid_postfix, nullptr, &fromAction, &context, &error);
    Require(error == 0 && fromAction == CountingSkip && context == &fromCalls, "FROM guest pair");
    ucnv_setFromUCallBack(converter, nullptr, reset, &fromAction, &context, &error);
    Require(error == 0 && fromAction == UCNV_FROM_U_CALLBACK_STOP_nid_postfix && !context, "FROM reset pair");
    ucnv_setFromUCallBack(converter, UCNV_FROM_U_CALLBACK_SUBSTITUTE_nid_postfix, nullptr, &fromAction, &context, &error);
    Require(error == 0 && !fromAction && context == reset, "FROM reset context");

    ucnv_setToUCallBack(converter, UCNV_TO_U_CALLBACK_SKIP_nid_postfix, first, &toAction, &context, &error);
    Require(error == 0 && toAction && !context, "TO default pair");
    ucnv_setToUCallBack(converter, UCNV_TO_U_CALLBACK_STOP_nid_postfix, nullptr, &toAction, &context, &error);
    Require(error == 0 && toAction == UCNV_TO_U_CALLBACK_SKIP_nid_postfix && context == first, "TO replaced pair");
    ucnv_setToUCallBack(converter, nullptr, reset, &toAction, &context, &error);
    Require(error == 0 && toAction == UCNV_TO_U_CALLBACK_STOP_nid_postfix && !context, "TO reset pair");
    ucnv_setToUCallBack(converter, UCNV_TO_U_CALLBACK_SUBSTITUTE_nid_postfix, nullptr, &toAction, &context, &error);
    Require(error == 0 && !toAction && context == reset, "TO reset context");

    u_releaseDefaultConverter_nid_postfix(converter);
}

std::uintptr_t g_expectedHostWriteAddress = 0;
std::size_t g_expectedHostWriteBytes = 0;
std::size_t g_expectedHostWriteHits = 0;

void ClobberErrnoHostWriteHook(std::uintptr_t address, std::size_t bytes) {
    if (address == g_expectedHostWriteAddress && bytes == g_expectedHostWriteBytes) ++g_expectedHostWriteHits;
    errno = EIO;
}

struct ScopedHostWriteHook {
    ScopedHostWriteHook() {
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&ClobberErrnoHostWriteHook);
    }
    ~ScopedHostWriteHook() {
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    }
};

template<class TCall>
void RequireRuntimeErrorKeepingErrno(TCall call, const char* message) {
    errno = 71;
    const auto notImplemented = NotImplementedCalls_nid_no_patch();
    bool faulted = false;
    try {
        call();
    } catch (const std::runtime_error& error) {
        faulted = std::strstr(error.what(), " called with an input the console module faults on") != nullptr;
    }
    Require(faulted && errno == 71 && NotImplementedCalls_nid_no_patch() == notImplemented, message);
}

void GetterRoundTrip() {
    std::int32_t error = 0;
    UConverter* converter = u_getDefaultConverter_nid_postfix(&error);
    Require(error == 0 && converter, "getter converter opens");
    Icu::ConverterFromUCallback fromAction = nullptr;
    Icu::ConverterToUCallback toAction = nullptr;
    Icu::ConverterFromUCallback previousFrom = nullptr;
    Icu::ConverterToUCallback previousTo = nullptr;
    const void* context = &error;
    const void* previous = nullptr;
    const char* first = "first";

    ucnv_setFromUCallBack(converter, UCNV_FROM_U_CALLBACK_SKIP_nid_postfix, first, &previousFrom, &previous, &error);
    errno = 71;
    ucnv_getFromUCallBack_nid_postfix(converter, &fromAction, &context);
    Require(errno == 71 && fromAction == UCNV_FROM_U_CALLBACK_SKIP_nid_postfix && context == first, "FROM getter default pair");
    ucnv_setFromUCallBack(converter, CountingSkip, &fromCalls, &previousFrom, &previous, &error);
    ucnv_getFromUCallBack_nid_postfix(converter, &fromAction, &context);
    Require(fromAction == CountingSkip && context == &fromCalls, "FROM getter guest pair");
    ucnv_setFromUCallBack(converter, previousFrom, previous, nullptr, nullptr, &error);
    ucnv_getFromUCallBack_nid_postfix(converter, &fromAction, &context);
    Require(error == 0 && fromAction == UCNV_FROM_U_CALLBACK_SKIP_nid_postfix && context == first, "FROM getter restored pair");

    ucnv_setToUCallBack(converter, UCNV_TO_U_CALLBACK_STOP_nid_postfix, first, &previousTo, &previous, &error);
    ucnv_getToUCallBack_nid_postfix(converter, &toAction, &context);
    Require(error == 0 && toAction == UCNV_TO_U_CALLBACK_STOP_nid_postfix && context == first, "TO getter pair");

    auto* badContext = reinterpret_cast<const void**>(std::uintptr_t{0x10});
    auto* badAction = reinterpret_cast<Icu::ConverterToUCallback*>(std::uintptr_t{0x10});
    toAction = UCNV_TO_U_CALLBACK_SKIP_nid_postfix;
    errno = 71;
    Require(Rejects([&] { ucnv_getToUCallBack_nid_postfix(converter, &toAction, badContext); }) && errno == 71,
            "getter rejects an unwritable context");
    Require(toAction == UCNV_TO_U_CALLBACK_SKIP_nid_postfix, "rejected getter leaves the action unchanged");
    context = first;
    Require(Rejects([&] { ucnv_getToUCallBack_nid_postfix(converter, badAction, &context); }) && context == first,
            "getter rejects an unwritable action");
    u_releaseDefaultConverter_nid_postfix(converter);
}

void SetterHostWrite() {
#ifdef _WIN32
    const std::size_t pageSize = 4096;
    auto* page = static_cast<char*>(VirtualAlloc(nullptr, pageSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    Require(page != nullptr, "allocate read-only callback output page");
    DWORD oldProtect = 0;
    Require(VirtualProtect(page, pageSize, PAGE_READONLY, &oldProtect) != 0, "protect callback output page");
#else
    const long configuredPageSize = sysconf(_SC_PAGESIZE);
    const std::size_t pageSize = static_cast<std::size_t>(configuredPageSize > 0 ? configuredPageSize : 4096);
    void* mapping = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(mapping != MAP_FAILED, "allocate read-only callback output page");
    auto* page = static_cast<char*>(mapping);
    Require(mprotect(page, pageSize, PROT_READ) == 0, "protect callback output page");
#endif

    std::int32_t error = 0;
    UConverter* converter = u_getDefaultConverter_nid_postfix(&error);
    Require(error == 0 && converter, "default converter opens for HostWrite test");

    auto* roFromAction = reinterpret_cast<Icu::ConverterFromUCallback*>(page);
    auto* roToAction = reinterpret_cast<Icu::ConverterToUCallback*>(page);
    auto* roContext = reinterpret_cast<const void**>(page + 32);
    auto* badFromAction = reinterpret_cast<Icu::ConverterFromUCallback*>(std::uintptr_t{0x10});
    auto* badContext = reinterpret_cast<const void**>(std::uintptr_t{0x10});
    Icu::ConverterFromUCallback validFromAction = nullptr;
    Icu::ConverterToUCallback validToAction = nullptr;
    const void* validContext = nullptr;

    {
        const ScopedHostWriteHook hostWriteHook;

        g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(roFromAction);
        g_expectedHostWriteBytes = sizeof(*roFromAction);
        g_expectedHostWriteHits = 0;
        RequireRuntimeErrorKeepingErrno(
            [&] { ucnv_setFromUCallBack(converter, UCNV_FROM_U_CALLBACK_SKIP_nid_postfix, nullptr, roFromAction, &validContext, &error); },
            "FROM setter rejects read-only oldAction and preserves errno");
        Require(g_expectedHostWriteHits == 1, "FROM setter opens HostWrite for read-only oldAction");

        g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(roContext);
        g_expectedHostWriteBytes = sizeof(*roContext);
        g_expectedHostWriteHits = 0;
        RequireRuntimeErrorKeepingErrno(
            [&] { ucnv_setFromUCallBack(converter, UCNV_FROM_U_CALLBACK_SKIP_nid_postfix, nullptr, &validFromAction, roContext, &error); },
            "FROM setter rejects read-only oldContext and preserves errno");
        Require(g_expectedHostWriteHits == 1, "FROM setter opens HostWrite for read-only oldContext");

        g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(badFromAction);
        g_expectedHostWriteBytes = sizeof(*badFromAction);
        g_expectedHostWriteHits = 0;
        RequireRuntimeErrorKeepingErrno(
            [&] { ucnv_setFromUCallBack(converter, UCNV_FROM_U_CALLBACK_SKIP_nid_postfix, nullptr, badFromAction, nullptr, &error); },
            "FROM setter rejects unmapped oldAction and preserves errno");
        Require(g_expectedHostWriteHits == 1, "FROM setter opens HostWrite for unmapped oldAction");

        g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(roToAction);
        g_expectedHostWriteBytes = sizeof(*roToAction);
        g_expectedHostWriteHits = 0;
        RequireRuntimeErrorKeepingErrno(
            [&] { ucnv_setToUCallBack(converter, UCNV_TO_U_CALLBACK_SKIP_nid_postfix, nullptr, roToAction, &validContext, &error); },
            "TO setter rejects read-only oldAction and preserves errno");
        Require(g_expectedHostWriteHits == 1, "TO setter opens HostWrite for read-only oldAction");

        g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(roContext);
        g_expectedHostWriteBytes = sizeof(*roContext);
        g_expectedHostWriteHits = 0;
        RequireRuntimeErrorKeepingErrno(
            [&] { ucnv_setToUCallBack(converter, UCNV_TO_U_CALLBACK_SKIP_nid_postfix, nullptr, &validToAction, roContext, &error); },
            "TO setter rejects read-only oldContext and preserves errno");
        Require(g_expectedHostWriteHits == 1, "TO setter opens HostWrite for read-only oldContext");

        g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(badContext);
        g_expectedHostWriteBytes = sizeof(*badContext);
        g_expectedHostWriteHits = 0;
        RequireRuntimeErrorKeepingErrno(
            [&] { ucnv_setToUCallBack(converter, UCNV_TO_U_CALLBACK_SKIP_nid_postfix, nullptr, nullptr, badContext, &error); },
            "TO setter rejects unmapped oldContext and preserves errno");
        Require(g_expectedHostWriteHits == 1, "TO setter opens HostWrite for unmapped oldContext");

        auto* badStatus = reinterpret_cast<std::int32_t*>(std::uintptr_t{0x10});
        auto* roStatus = reinterpret_cast<std::int32_t*>(page + 64);
        RequireRuntimeErrorKeepingErrno(
            [&] { ucnv_setFromUCallBack(converter, UCNV_FROM_U_CALLBACK_SKIP_nid_postfix, nullptr, nullptr, nullptr, badStatus); },
            "FROM setter faults on an unreadable status");
        RequireRuntimeErrorKeepingErrno(
            [&] { ucnv_setToUCallBack(converter, UCNV_TO_U_CALLBACK_SKIP_nid_postfix, nullptr, nullptr, nullptr, badStatus); },
            "TO setter faults on an unreadable status");
        RequireRuntimeErrorKeepingErrno(
            [&] { ucnv_setFromUCallBack(nullptr, UCNV_FROM_U_CALLBACK_SKIP_nid_postfix, nullptr, nullptr, nullptr, roStatus); },
            "FROM setter faults on a read-only status for a null converter");
        RequireRuntimeErrorKeepingErrno(
            [&] { ucnv_setToUCallBack(nullptr, UCNV_TO_U_CALLBACK_SKIP_nid_postfix, nullptr, nullptr, nullptr, roStatus); },
            "TO setter faults on a read-only status for a null converter");
        Require(*roStatus == 0, "read-only status stays zero");

        errno = EBUSY;
        g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(&validFromAction);
        g_expectedHostWriteBytes = sizeof(validFromAction);
        g_expectedHostWriteHits = 0;
        ucnv_setFromUCallBack(converter, UCNV_FROM_U_CALLBACK_SKIP_nid_postfix, nullptr, &validFromAction, &validContext, &error);
        Require(error == 0 && g_expectedHostWriteHits >= 2 && errno == EBUSY,
                "FROM setter opens HostWrite on valid output and preserves host errno");

        errno = EBUSY;
        g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(&validToAction);
        g_expectedHostWriteBytes = sizeof(validToAction);
        g_expectedHostWriteHits = 0;
        ucnv_setToUCallBack(converter, UCNV_TO_U_CALLBACK_SKIP_nid_postfix, nullptr, &validToAction, &validContext, &error);
        Require(error == 0 && g_expectedHostWriteHits >= 2 && errno == EBUSY,
                "TO setter opens HostWrite on valid output and preserves host errno");
    }

    u_releaseDefaultConverter_nid_postfix(converter);
#ifdef _WIN32
    VirtualFree(page, 0, MEM_RELEASE);
#else
    munmap(page, pageSize);
#endif
}

}

int main() {
    PolicyMatrix();
    IgnoredPointers();
    InaccessiblePointers();
    InvalidReasons();
    ReplacementCallbacks();
    SetterArguments();
    SetterRoundTrip();
    GetterRoundTrip();
    WriteBytes();
    SetterHostWrite();
}
