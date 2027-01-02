#include "prx/libSceJson2/include/Api.hpp"
#include "tests/TemporaryFile.hpp"
#include <bit>
#include <cfenv>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <string>
#include <string_view>

#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

using namespace SceJson2;

static int failures = 0;

static void Expect(bool valid, const std::string& what) {
    if (valid) return;
    std::fprintf(stderr, "GuestJsonConsoleValues: %s\n", what.c_str());
    ++failures;
}

static void* APS5_VABI Allocate(void*, std::size_t bytes, void*) { return std::malloc(bytes); }
static void APS5_VABI Free(void*, void* memory, void*) { std::free(memory); }
static void APS5_VABI Notify(void*, int, std::size_t, void*) {}
static void* const allocatorVtable[]{nullptr, nullptr, reinterpret_cast<void*>(Allocate), reinterpret_cast<void*>(Free), reinterpret_cast<void*>(Notify)};
static const void* allocator = allocatorVtable;

static constexpr int parseError = static_cast<int>(0x80848101);

static std::string Serialized(Value& value) {
    String text;
    _ZN3sce4Json6StringC1Ev(&text);
    Expect(_ZN3sce4Json5Value9serializeERNS0_6StringE(&value, &text) == 0, "serialize failed");
    std::string result = _ZNK3sce4Json6String5c_strEv(&text);
    _ZN3sce4Json6StringD1Ev(&text);
    return result;
}

static void ExpectParse(std::string_view input, int result, ValueType type, std::string_view output, std::optional<std::uint64_t> bits = std::nullopt) {
    const std::string name = "parse " + std::string(input.substr(0, 24)) + ": ";
    Value value;
    _ZN3sce4Json5ValueC1Ev(&value);
    const std::string text(input);
    const int parsed = _ZN3sce4Json6Parser5parseERNS0_5ValueEPKcm(&value, text.c_str(), text.size());
    const auto parsedType = _ZNK3sce4Json5Value7getTypeEv(&value);
    char numbers[96];
    std::snprintf(numbers, sizeof(numbers), "returned 0x%08x, type %d", static_cast<unsigned>(parsed), static_cast<int>(parsedType));
    Expect(parsed == result && parsedType == type, name + numbers);
    if (bits && parsedType == TypeReal) Expect(std::bit_cast<std::uint64_t>(*_ZNK3sce4Json5Value7getRealEv(&value)) == *bits, name + "another number");
    const auto serialized = Serialized(value);
    Expect(serialized == output, name + "serialized as " + serialized.substr(0, 60));
    _ZN3sce4Json5ValueD1Ev(&value);
}

static void ExpectRounded(int mode, std::string_view input, std::uint64_t bits) {
    const std::string name = "parse " + std::string(input) + " with rounding mode " + std::to_string(mode) + ": ";
    Value value;
    _ZN3sce4Json5ValueC1Ev(&value);
    const std::string text(input);
    const int saved = std::fegetround();
    std::fesetround(mode);
    const auto start = std::chrono::steady_clock::now();
    const int parsed = _ZN3sce4Json6Parser5parseERNS0_5ValueEPKcm(&value, text.c_str(), text.size());
    const auto elapsed = std::chrono::steady_clock::now() - start;
    std::fesetround(saved);
    Expect(elapsed < std::chrono::seconds(2), name + "took too long");
    Expect(parsed == 0 && _ZNK3sce4Json5Value7getTypeEv(&value) == TypeReal, name + "not a real");
    if (_ZNK3sce4Json5Value7getTypeEv(&value) == TypeReal) Expect(std::bit_cast<std::uint64_t>(*_ZNK3sce4Json5Value7getRealEv(&value)) == bits, name + "another number");
    _ZN3sce4Json5ValueD1Ev(&value);
}

static void ExpectReal(double number, std::string_view output) {
    Value value;
    _ZN3sce4Json5ValueC1Ed(&value, number);
    const auto serialized = Serialized(value);
    Expect(serialized == output, "real " + std::string(output) + " serialized as " + serialized);
    _ZN3sce4Json5ValueD1Ev(&value);
}

static std::string Notified(int error, std::size_t size) {
    std::fflush(stdout);
    auto* captured = TemporaryFile::Open();
    if (captured == nullptr) {
        Expect(false, "open a capture file");
        return {};
    }
#ifdef _WIN32
    const int saved = ::_dup(::_fileno(stdout));
    const bool redirected = saved >= 0 && ::_dup2(::_fileno(captured), ::_fileno(stdout)) == 0;
#else
    const int saved = ::dup(::fileno(stdout));
    const bool redirected = saved >= 0 && ::dup2(::fileno(captured), ::fileno(stdout)) == ::fileno(stdout);
#endif
    if (redirected) _ZN3sce4Json12MemAllocator11notifyErrorEimPv(&allocator, error, size, nullptr);
    std::fflush(stdout);
    if (saved >= 0) {
#ifdef _WIN32
        ::_dup2(saved, ::_fileno(stdout));
        ::_close(saved);
#else
        ::dup2(saved, ::fileno(stdout));
        ::close(saved);
#endif
    }
    Expect(redirected, "redirect stdout");
    std::rewind(captured);
    std::string output;
    char buffer[256];
    std::size_t read = 0;
    while ((read = std::fread(buffer, 1, sizeof(buffer), captured)) != 0) output.append(buffer, read);
    std::fclose(captured);
    return output;
}

static void ExpectNotified(unsigned error, std::size_t size, std::string_view output) {
    const auto printed = Notified(static_cast<int>(error), size);
    Expect(printed == output, "notifyError printed " + printed);
}

static Value replacement;
static int mismatches = 0;
static ValueType mismatchType = TypeNull;
static const Value* mismatchSelf = nullptr;
static const Value* mismatchParent = nullptr;
static void* mismatchContext = nullptr;

static const Value& APS5_VABI OnMismatch(ValueType expected, const Value* self, const Value* parent, void* context) {
    ++mismatches;
    mismatchType = expected;
    mismatchSelf = self;
    mismatchParent = parent;
    mismatchContext = context;
    return replacement;
}

static int accessFailures = 0;
static const Value* accessedValue = nullptr;

static void APS5_VABI OnAccessFailure(int error, const String* key, const std::size_t* index, const Value* parent, const Value* value, void* context) {
    ++accessFailures;
    accessedValue = value;
    Expect(error == static_cast<int>(0x80848115), "access failure error");
    Expect(key != nullptr && std::strcmp(_ZNK3sce4Json6String5c_strEv(key), "missing") == 0, "access failure key");
    Expect(index == nullptr && parent == nullptr && context == &accessFailures, "access failure arguments");
}

static std::string Nested(std::size_t depth) { return std::string(depth, '[') + std::string(depth, ']'); }

int main() {
    std::uint8_t initializer[16]{};
    _ZN3sce4Json11InitializerC1Ev(initializer);
    InitParameter2 parameter;
    std::memset(&parameter, 0xa5, sizeof(parameter));
    _ZN3sce4Json14InitParameter2C1Ev(&parameter);
    Expect(parameter.allocator == nullptr && parameter.userData == nullptr && parameter.fileBufferSize == 0 && parameter.specialFloatFormatType == 2, "parameter after its constructor");
    _ZN3sce4Json14InitParameter212setAllocatorEPNS0_12MemAllocatorEPv(&parameter, &allocator, nullptr);
    Expect(_ZN3sce4Json11Initializer10initializeEPKNS0_14InitParameter2E(initializer, &parameter) == 0, "initialize");
    _ZN3sce4Json5ValueC1El(&replacement, 42);

    ExpectParse("1e309", 0, TypeReal, "inf", 0x7ff0000000000000);
    ExpectParse("-1e309", 0, TypeReal, "-inf", 0xfff0000000000000);
    ExpectParse("1e-400", 0, TypeReal, "0", 0);
    ExpectParse("", parseError, TypeNull, "null");
    ExpectParse("01", 0, TypeUInteger, "1");
    ExpectParse("1.", 0, TypeReal, "1", 0x3ff0000000000000);
    ExpectParse("[1.,2]", 0, TypeArray, "[1,2]");
    ExpectParse(".5", parseError, TypeNull, "null");
    ExpectParse("[1,]", parseError, TypeArray, "[1,null]");
    ExpectParse("{\"a\":1,}", parseError, TypeObject, "{\"a\":1}");
    ExpectParse("1 x", 0, TypeUInteger, "1");
    ExpectParse("\"abc\"", 0, TypeString, "\"abc\"");
    ExpectParse("0.1e1", 0, TypeReal, "1", 0x3ff0000000000000);
    ExpectParse("1E+2", 0, TypeReal, "100", 0x4059000000000000);
    ExpectParse("1e4294967295", 0, TypeReal, "inf", 0x7ff0000000000000);
    ExpectParse("1e4294967296", 0, TypeReal, "inf", 0x7ff0000000000000);
    ExpectParse("1e4294967297", 0, TypeReal, "inf", 0x7ff0000000000000);
    ExpectParse("1e4294967604", 0, TypeReal, "inf", 0x7ff0000000000000);
    ExpectParse("1e18446744073709551617", 0, TypeReal, "inf", 0x7ff0000000000000);
    ExpectParse("1e-4294967296", 0, TypeReal, "0", 0);
    ExpectParse("1e-4294967297", 0, TypeReal, "0", 0);
    ExpectParse("0e4294967297", 0, TypeReal, "0", 0);
    ExpectParse("1e000000000000000000002", 0, TypeReal, "100", 0x4059000000000000);
    ExpectRounded(FE_TOWARDZERO, "1e4294967296", 0x7fefffffffffffff);
    ExpectRounded(FE_DOWNWARD, "1e4294967295", 0x7fefffffffffffff);
    ExpectRounded(FE_UPWARD, "1e-4294967296", 1);
    ExpectParse(Nested(512), 0, TypeArray, Nested(512));
    ExpectParse(Nested(513), parseError, TypeArray, std::string(512, '[') + "null" + std::string(512, ']'));

    ExpectReal(0.1, "0.10000000000000001");
    ExpectReal(1.0, "1");
    ExpectReal(-0.0, "-0");
    ExpectReal(1e21, "1e+21");
    ExpectReal(1e-7, "9.9999999999999995e-08");
    ExpectReal(5e-324, "4.9406564584124654e-324");
    ExpectReal(123456789012345680.0, "1.2345678901234568e+17");
    ExpectReal(0.30000000000000004, "0.30000000000000004");

    ExpectNotified(0x80848102, 4096, "[libSceJson] Allocation Fail. size = 4096\n");
    ExpectNotified(0x80848101, 4097, "[libSceJson] unknown notification[0x80848101]\n");
    ExpectNotified(0x80848120, 4099, "[libSceJson] unknown notification[0x80848120]\n");
    ExpectNotified(0, 4100, "[libSceJson] unknown notification[0]\n");
    ExpectNotified(1, 4101, "[libSceJson] unknown notification[0x1]\n");

    Array array;
    _ZN3sce4Json5ArrayC1Ev(&array);
    _ZN3sce4Json5Array9pop_frontEv(&array);
    Expect(_ZNK3sce4Json5Array4sizeEv(&array) == 0, "pop_front of an empty array");
    Expect(_ZNK3sce4Json5Array5frontEv(&array) == _ZNK3sce4Json5Array4backEv(&array), "front and back of an empty array");
    _ZN3sce4Json5ArrayD1Ev(&array);

    for (const char* content : {"hello", ""}) {
        String text;
        _ZN3sce4Json6StringC1EPKc(&text, content);
        const auto length = std::strlen(content);
        Expect(_ZNK3sce4Json6String2atEm(&text, length) == 0 && _ZNK3sce4Json6String2atEm(&text, length + 5) == 0, "at behind the end");
        Expect(_ZNK3sce4Json6String4findEPKcm(&text, nullptr, 0) == 0, "find of a null text");
        Expect(_ZNK3sce4Json6String4findEPKcm(&text, "", 99) == _ZN3sce4Json6String4nposE, "find behind the end");
        Expect(_ZNK3sce4Json6String5rfindEcm(&text, 'x', _ZN3sce4Json6String4nposE) == _ZN3sce4Json6String4nposE, "rfind of a missing character");
        _ZN3sce4Json6StringD1Ev(&text);
    }
    Expect(_ZN3sce4Json6String4nposE == SIZE_MAX, "npos");

    Value text;
    _ZN3sce4Json5ValueC1EPKc(&text, "text");
    Expect(*_ZNK3sce4Json5Value10getIntegerEv(&text) == 0, "integer of a text without a handler");
    Expect(_ZN3sce4Json5Value22setTypeMismatchHandlerEPFRKS1_NS0_9ValueTypeEPS2_S5_PvES6_(&text, OnMismatch, &mismatches) == 0, "set a mismatch handler");
    Expect(_ZNK3sce4Json5Value10getIntegerEv(&text) == &replacement.integer, "integer of the handler's value");
    Expect(mismatches == 1 && mismatchType == TypeInteger && mismatchSelf == &text && mismatchParent == nullptr && mismatchContext == &mismatches, "mismatch handler arguments");
    _ZN3sce4Json5ValueD1Ev(&text);

    Value object;
    _ZN3sce4Json5ValueC1Ev(&object);
    const std::string_view source = "{\"a\":1}";
    Expect(_ZN3sce4Json6Parser5parseERNS0_5ValueEPKcm(&object, source.data(), source.size()) == 0, "parse an object");
    const auto* missing = _ZNK3sce4Json5ValueixEPKc(&object, "missing");
    Expect(missing != nullptr && _ZNK3sce4Json5Value7getTypeEv(missing) == TypeNull, "missing key without a handler");
    Expect(_ZN3sce4Json5Value30setElementAccessFailureHandlerEPFviPKNS0_6StringEPKmPKS1_S8_PvES9_(&object, OnAccessFailure, &accessFailures) == 0, "set an access handler");
    Expect(_ZNK3sce4Json5ValueixEPKc(&object, "missing") == missing, "missing key with a handler");
    Expect(accessFailures == 1 && accessedValue == &object, "access failure handler calls");
    const auto* present = _ZNK3sce4Json5ValueixEPKc(&object, "a");
    Expect(_ZNK3sce4Json5Value7getTypeEv(present) == TypeUInteger && *_ZNK3sce4Json5Value11getUIntegerEv(present) == 1, "present key");
    _ZN3sce4Json5ValueD1Ev(&object);

    constexpr auto setGlobal = _ZN3sce4Json11Initializer28setGlobalTypeMismatchHandlerEPFRKNS0_5ValueENS0_9ValueTypeEPS3_S6_PvES7_;
    Expect(setGlobal(initializer, OnMismatch, &accessFailures) == 0, "set the global mismatch handler");
    _ZN3sce4Json5ValueC1EPKc(&text, "text");
    Expect(_ZNK3sce4Json5Value10getIntegerEv(&text) == &replacement.integer, "integer of the global handler's value");
    Expect(mismatches == 2 && mismatchSelf == &text && mismatchContext == &accessFailures, "global mismatch handler arguments");
    Expect(setGlobal(initializer, nullptr, nullptr) == static_cast<int>(0x80848120), "clear the global mismatch handler");
    _ZN3sce4Json5ValueD1Ev(&text);

    _ZN3sce4Json5ValueD1Ev(&replacement);
    Expect(_ZN3sce4Json11Initializer9terminateEv(initializer) == 0, "terminate");
    _ZN3sce4Json11InitializerD1Ev(initializer);
    return failures == 0 ? 0 : 1;
}
