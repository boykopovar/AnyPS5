#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libSceIcu/tests/RecoveredSignatureChecks.hpp"
#include "prx/libc/include/General.hpp"
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <initializer_list>
#include <source_location>
#include <stdexcept>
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

namespace UlistfmtClose {

using IcuRecoveredTest::Require;

static_assert(std::is_same_v<decltype(&ulistfmt_close_nid_postfix), void (APS5_VABI*)(UListFormatter*)>);

namespace {

bool ThrowsNotImplemented(UListFormatter* listfmt) {
    try {
        ulistfmt_close_nid_postfix(listfmt);
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

}

void Run() {
    ulistfmt_close_nid_postfix(nullptr);
    ulistfmt_close_nid_postfix(nullptr);

    alignas(8) std::array<std::uint8_t, 64> bytes{};
    bytes.fill(0xa5);
    const auto expected = bytes;
    Require(ThrowsNotImplemented(reinterpret_cast<UListFormatter*>(bytes.data())), "non-null list formatter throws");
    Require(bytes == expected, "non-null list formatter bytes stay untouched");
    Require(ThrowsNotImplemented(reinterpret_cast<UListFormatter*>(std::uintptr_t{1})), "unmapped non-null list formatter throws before dereference");
}

} // namespace UlistfmtClose

namespace UlistfmtCloseResult {

using IcuRecoveredTest::Filler;
using IcuRecoveredTest::Require;
using IcuRecoveredTest::RequireNoThrow;
using IcuRecoveredTest::RequireThrows;
using IcuRecoveredTest::Unchanged;

static_assert(std::is_same_v<decltype(&ulistfmt_closeResult_nid_postfix), void (APS5_VABI*)(UFormattedList*)>);

void Run() {
    RequireNoThrow([] { ulistfmt_closeResult_nid_postfix(nullptr); });
    RequireNoThrow([] { ulistfmt_closeResult_nid_postfix(nullptr); });

    const auto storage = Filler();
    RequireThrows([&] { ulistfmt_closeResult_nid_postfix(reinterpret_cast<UFormattedList*>(const_cast<std::uint32_t*>(storage.data()))); });
    Require(Unchanged(storage));
    RequireThrows([&] { ulistfmt_closeResult_nid_postfix(reinterpret_cast<UFormattedList*>(std::uintptr_t{1})); });
}

} // namespace UlistfmtCloseResult

namespace UlistfmtFormat {

using IcuRecoveredTest::Require;
using IcuRecoveredTest::RequireThrows;

static_assert(std::is_same_v<decltype(&ulistfmt_format_nid_postfix), std::int32_t (APS5_VABI*)(const UListFormatter*, const char16_t* const*, const std::int32_t*, std::int32_t, char16_t*, std::int32_t, std::int32_t*)>);

namespace {

constexpr std::int32_t IllegalArgument = 1;

constexpr std::uint32_t FillerWord = 0xa5a5a5a5;

std::array<std::uint32_t, 4> Filler() {
    std::array<std::uint32_t, 4> storage{};
    storage.fill(FillerWord);
    return storage;
}

bool Unchanged(const std::array<std::uint32_t, 4>& storage) {
    for (const auto word : storage) {
        if (word != FillerWord) return false;
    }
    return true;
}

} // namespace

void Run() {
    const std::array<std::int32_t, 7> failing{1, 2, 7, 15, 16, 27, 0x7fffffff};
    const std::array<std::int32_t, 4> passing{0, -128, -124, -1};
    auto formatterStorage = Filler();
    const auto* formatter = reinterpret_cast<const UListFormatter*>(formatterStorage.data());
    std::array<char16_t, 4> result{u'x', u'y', u'z', 0};
    const auto probeResult = result;
    std::array<std::int32_t, 1> lengths{3};
    const char16_t* strings[1] = {result.data()};

    for (const auto incoming : failing) {
        std::int32_t status = incoming;
        Require(ulistfmt_format_nid_postfix(nullptr, nullptr, nullptr, 0, nullptr, 0, &status) == -1);
        Require(status == incoming);

        status = incoming;
        Require(ulistfmt_format_nid_postfix(formatter, nullptr, nullptr, -1, result.data(), 4, &status) == -1);
        Require(status == incoming);

        status = incoming;
        Require(ulistfmt_format_nid_postfix(formatter, strings, lengths.data(), 1, result.data(), 4, &status) == -1);
        Require(status == incoming);
        Require(result == probeResult);
        Require(Unchanged(formatterStorage));
    }

    for (const auto incoming : passing) {
        std::int32_t status = incoming;
        Require(ulistfmt_format_nid_postfix(formatter, strings, lengths.data(), 1, nullptr, 4, &status) == -1);
        Require(status == IllegalArgument);

        status = incoming;
        Require(ulistfmt_format_nid_postfix(formatter, strings, lengths.data(), 1, result.data(), -1, &status) == -1);
        Require(status == IllegalArgument);
        Require(result == probeResult);
        Require(Unchanged(formatterStorage));

        for (const std::int32_t count : {-1, -2, INT32_MIN}) {
            status = incoming;
            Require(ulistfmt_format_nid_postfix(formatter, strings, lengths.data(), count, result.data(), 4, &status) == -1);
            Require(status == IllegalArgument);
            Require(result == probeResult);

            status = incoming;
            Require(ulistfmt_format_nid_postfix(formatter, nullptr, nullptr, count, nullptr, 0, &status) == -1);
            Require(status == IllegalArgument);
        }

        for (const std::int32_t count : {1, 2, 5, INT32_MAX}) {
            status = incoming;
            Require(ulistfmt_format_nid_postfix(formatter, nullptr, lengths.data(), count, result.data(), 4, &status) == -1);
            Require(status == IllegalArgument);
            Require(result == probeResult);

            status = incoming;
            Require(ulistfmt_format_nid_postfix(formatter, nullptr, nullptr, count, nullptr, 0, &status) == -1);
            Require(status == IllegalArgument);
        }
        Require(Unchanged(formatterStorage));
    }

    for (const auto incoming : passing) {
        std::int32_t status = incoming;
        RequireThrows([&] { ulistfmt_format_nid_postfix(formatter, strings, lengths.data(), 1, result.data(), 4, &status); });
        Require(status == incoming);
        Require(result == probeResult);
        Require(Unchanged(formatterStorage));

        status = incoming;
        RequireThrows([&] { ulistfmt_format_nid_postfix(formatter, nullptr, nullptr, 0, nullptr, 0, &status); });
        Require(status == incoming);

        status = incoming;
        RequireThrows([&] { ulistfmt_format_nid_postfix(formatter, nullptr, nullptr, 0, result.data(), 4, &status); });
        Require(status == incoming);
        Require(result == probeResult);
    }

    RequireThrows([&] { ulistfmt_format_nid_postfix(formatter, strings, lengths.data(), 1, result.data(), 4, nullptr); });
    Require(result == probeResult);
}

} // namespace UlistfmtFormat

namespace UlistfmtFormatStringsToResult {

using IcuRecoveredTest::Require;
using IcuRecoveredTest::RequireThrows;

static_assert(std::is_same_v<decltype(&ulistfmt_formatStringsToResult_nid_postfix), void (APS5_VABI*)(const UListFormatter*, const char16_t* const*, const std::int32_t*, std::int32_t, UFormattedList*, std::int32_t*)>);

namespace {

constexpr std::int32_t IllegalArgument = 1;

constexpr std::uint32_t FillerWord = 0xa5a5a5a5;

std::array<std::uint32_t, 4> Filler() {
    std::array<std::uint32_t, 4> storage{};
    storage.fill(FillerWord);
    return storage;
}

bool Unchanged(const std::array<std::uint32_t, 4>& storage) {
    for (const auto word : storage) {
        if (word != FillerWord) return false;
    }
    return true;
}

} // namespace

void Run() {
    const std::array<std::int32_t, 7> failing{1, 2, 7, 15, 16, 27, 0x7fffffff};
    const std::array<std::int32_t, 4> passing{0, -128, -124, -1};
    auto formatterStorage = Filler();
    auto resultStorage = Filler();
    const auto* formatter = reinterpret_cast<const UListFormatter*>(formatterStorage.data());
    auto* result = reinterpret_cast<UFormattedList*>(resultStorage.data());
    std::array<char16_t, 4> item{u'a', u'b', u'c', 0};
    const auto probeItem = item;
    std::array<std::int32_t, 1> lengths{3};
    const char16_t* strings[1] = {item.data()};

    for (const auto incoming : failing) {
        std::int32_t status = incoming;
        ulistfmt_formatStringsToResult_nid_postfix(nullptr, nullptr, nullptr, 0, nullptr, &status);
        Require(status == incoming);

        status = incoming;
        ulistfmt_formatStringsToResult_nid_postfix(formatter, strings, lengths.data(), 1, result, &status);
        Require(status == incoming);
        Require(Unchanged(formatterStorage) && Unchanged(resultStorage));
        Require(item == probeItem);
    }

    for (const auto incoming : passing) {
        std::int32_t status = incoming;
        ulistfmt_formatStringsToResult_nid_postfix(formatter, strings, lengths.data(), 1, nullptr, &status);
        Require(status == IllegalArgument);
        Require(item == probeItem);

        status = incoming;
        ulistfmt_formatStringsToResult_nid_postfix(nullptr, nullptr, nullptr, 0, nullptr, &status);
        Require(status == IllegalArgument);
    }

    for (const auto incoming : passing) {
        std::int32_t status = incoming;
        RequireThrows([&] { ulistfmt_formatStringsToResult_nid_postfix(formatter, strings, lengths.data(), 1, result, &status); });
        Require(status == incoming);
        Require(Unchanged(formatterStorage) && Unchanged(resultStorage));
        Require(item == probeItem);
    }

    RequireThrows([&] { ulistfmt_formatStringsToResult_nid_postfix(formatter, strings, lengths.data(), 1, result, nullptr); });
    Require(Unchanged(resultStorage));
}

} // namespace UlistfmtFormatStringsToResult

namespace UlistfmtOpenForType {

using IcuRecoveredTest::Require;
using IcuRecoveredTest::RequireThrows;

static_assert(std::is_same_v<decltype(&ulistfmt_openForType_nid_postfix), UListFormatter* (APS5_VABI*)(const char*, UListFormatterType, UListFormatterWidth, std::int32_t*)>);

void Run() {
    const std::array<std::int32_t, 7> failing{1, 2, 7, 15, 16, 27, 0x7fffffff};
    const std::array<std::int32_t, 4> passing{0, -128, -124, -1};
    for (const auto incoming : failing) {
        std::int32_t status = incoming;
        Require(ulistfmt_openForType_nid_postfix("en", 0, 0, &status) == nullptr);
        Require(status == incoming);

        status = incoming;
        Require(ulistfmt_openForType_nid_postfix(nullptr, 3, 2, &status) == nullptr);
        Require(status == incoming);
    }

    for (const auto incoming : passing) {
        std::int32_t status = incoming;
        if (auto* fmt = ulistfmt_openForType_nid_postfix("en", 0, 0, &status)) ulistfmt_close_nid_postfix(fmt);

        status = incoming;
        if (auto* fmt = ulistfmt_openForType_nid_postfix(nullptr, 3, 2, &status)) ulistfmt_close_nid_postfix(fmt);
    }

    RequireThrows([&] { ulistfmt_openForType_nid_postfix("en", 0, 0, nullptr); });
}

} // namespace UlistfmtOpenForType

namespace UlistfmtOpenResult {

using IcuRecoveredTest::Filler;
using IcuRecoveredTest::Require;
using IcuRecoveredTest::RequireNoThrow;
using IcuRecoveredTest::RequireThrows;
using IcuRecoveredTest::Unchanged;

static_assert(std::is_same_v<decltype(&ulistfmt_openResult_nid_postfix), UFormattedList* (APS5_VABI*)(std::int32_t*)>);

void Run() {
    const std::array<std::int32_t, 7> failing{1, 2, 7, 15, 16, 27, 0x7fffffff};
    const std::array<std::int32_t, 4> passing{0, -128, -124, -1};
    for (const auto incoming : failing) {
        std::int32_t status = incoming;
        Require(ulistfmt_openResult_nid_postfix(&status) == nullptr);
        Require(status == incoming);
    }

    for (const auto incoming : passing) {
        std::int32_t status = incoming;
        auto* res = ulistfmt_openResult_nid_postfix(&status);
        Require(status <= 0 && res != nullptr);
        ulistfmt_closeResult_nid_postfix(res);
    }

    RequireThrows([&] { ulistfmt_openResult_nid_postfix(nullptr); });
}

} // namespace UlistfmtOpenResult

namespace UlistfmtResultAsValue {

using IcuRecoveredTest::Filler;
using IcuRecoveredTest::Require;
using IcuRecoveredTest::RequireThrows;
using IcuRecoveredTest::Unchanged;

static_assert(std::is_same_v<decltype(&ulistfmt_resultAsValue_nid_postfix), const UFormattedValue* (APS5_VABI*)(const UFormattedList*, std::int32_t*)>);

namespace {

constexpr std::int32_t IllegalArgument = 1;
constexpr std::array<std::int32_t, 7> Failing{1, 2, 7, 15, 16, 27, 0x7fffffff};
constexpr std::array<std::int32_t, 4> Passing{0, -128, -124, -1};

} // namespace

void Run() {
    const auto storage = Filler();
    const auto result = reinterpret_cast<const UFormattedList*>(storage.data());
    for (const auto incoming : Failing) {
        std::int32_t status = incoming;
        Require(ulistfmt_resultAsValue_nid_postfix(result, &status) == nullptr);
        Require(ulistfmt_resultAsValue_nid_postfix(nullptr, &status) == nullptr);
        Require(status == incoming);
    }
    for (const auto incoming : Passing) {
        std::int32_t status = incoming;
        Require(ulistfmt_resultAsValue_nid_postfix(nullptr, &status) == nullptr);
        Require(status == IllegalArgument);
        status = incoming;
        RequireThrows([&] { ulistfmt_resultAsValue_nid_postfix(result, &status); });
        Require(status == incoming);
    }
    RequireThrows([&] { ulistfmt_resultAsValue_nid_postfix(result, nullptr); });
    RequireThrows([] { ulistfmt_resultAsValue_nid_postfix(nullptr, nullptr); });
    Require(Unchanged(storage));
}

} // namespace UlistfmtResultAsValue

namespace UlistfmtLifecycle {

using IcuRecoveredTest::Require;

void Run() {
    std::int32_t status = 0;
    auto* result = ulistfmt_openResult_nid_postfix(&status);
    Require(status <= 0 && result != nullptr);
    const auto* value = ulistfmt_resultAsValue_nid_postfix(result, &status);
    Require(status <= 0 && value != nullptr);

    auto* formatter = ulistfmt_openForType_nid_postfix("en", 0, 0, &status);
    if (formatter != nullptr) {
        Require(status <= 0);
        const std::array<char16_t, 2> one{u'A', 0};
        const std::array<char16_t, 2> two{u'B', 0};
        const char16_t* items[2] = {one.data(), two.data()};
        const std::int32_t lengths[2] = {1, 1};
        std::array<char16_t, 32> out{};
        const std::int32_t outLen = ulistfmt_format_nid_postfix(formatter, items, lengths, 2, out.data(), 32, &status);
        Require(status <= 0 && outLen > 0);
        ulistfmt_formatStringsToResult_nid_postfix(formatter, items, lengths, 2, result, &status);
        Require(status <= 0);
        const char16_t* nullZeroItems[2] = {nullptr, two.data()};
        const std::int32_t nullZeroLengths[2] = {0, 1};
        const std::int32_t emptyFirstLen =
            ulistfmt_format_nid_postfix(formatter, nullZeroItems, nullZeroLengths, 2, out.data(), 32, &status);
        Require(status <= 0 && emptyFirstLen > 0);
        ulistfmt_close_nid_postfix(formatter);
    } else {
        Require(status == 2);
    }

    ulistfmt_closeResult_nid_postfix(result);
}

} // namespace UlistfmtLifecycle

namespace UlistfmtGuestPointers {

using IcuRecoveredTest::Require;

namespace {

template<typename TCall>
void RequireGuestFault(TCall call, const char* what) {
    const auto notImplemented = NotImplementedCalls_nid_no_patch();
    bool faulted = false;
    try {
        call();
    } catch (const std::runtime_error& error) {
        faulted = std::strstr(error.what(), " called with an input the console module faults on") != nullptr;
    }
    Require(faulted && NotImplementedCalls_nid_no_patch() == notImplemented, what);
}

} // namespace

void Run() {
    auto* unreadable = reinterpret_cast<std::int32_t*>(std::uintptr_t{0x10});
    RequireGuestFault([&] { ulistfmt_format_nid_postfix(nullptr, nullptr, nullptr, 0, nullptr, 0, unreadable); },
                      "ulistfmt_format reads the status");
    RequireGuestFault([&] { ulistfmt_formatStringsToResult_nid_postfix(nullptr, nullptr, nullptr, 0, nullptr, unreadable); },
                      "ulistfmt_formatStringsToResult reads the status");
    RequireGuestFault([&] { ulistfmt_openResult_nid_postfix(unreadable); }, "ulistfmt_openResult reads the status");
    RequireGuestFault([&] { ulistfmt_resultAsValue_nid_postfix(nullptr, unreadable); }, "ulistfmt_resultAsValue reads the status");

    const std::size_t pageSize =
#ifdef _WIN32
        4096;
#else
        static_cast<std::size_t>(sysconf(_SC_PAGESIZE) > 0 ? sysconf(_SC_PAGESIZE) : 4096);
#endif
#ifdef _WIN32
    void* page = VirtualAlloc(nullptr, pageSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    Require(page != nullptr, "allocate the status page");
#else
    void* page = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(page != MAP_FAILED, "allocate the status page");
#endif
    std::memset(page, 0, sizeof(std::int32_t));
#ifdef _WIN32
    DWORD oldProtect = 0;
    Require(VirtualProtect(page, pageSize, PAGE_READONLY, &oldProtect) != 0, "protect the status page");
#else
    Require(mprotect(page, pageSize, PROT_READ) == 0, "protect the status page");
#endif
    auto* readOnly = static_cast<std::int32_t*>(page);

    RequireGuestFault([&] { ulistfmt_format_nid_postfix(nullptr, nullptr, nullptr, 0, nullptr, 4, readOnly); },
                      "ulistfmt_format writes the illegal argument status");
    RequireGuestFault([&] { ulistfmt_formatStringsToResult_nid_postfix(nullptr, nullptr, nullptr, 0, nullptr, readOnly); },
                      "ulistfmt_formatStringsToResult writes the illegal argument status");
    RequireGuestFault([&] { ulistfmt_resultAsValue_nid_postfix(nullptr, readOnly); },
                      "ulistfmt_resultAsValue writes the illegal argument status");
    Require(*readOnly == 0, "read-only status stays zero");

    auto* result = ulistfmt_openResult_nid_postfix(readOnly);
    Require(result != nullptr, "ulistfmt_openResult leaves a successful read-only status alone");
    Require(ulistfmt_resultAsValue_nid_postfix(result, readOnly) != nullptr,
            "ulistfmt_resultAsValue leaves a successful read-only status alone");
    ulistfmt_closeResult_nid_postfix(result);

#ifdef _WIN32
    VirtualFree(page, 0, MEM_RELEASE);
#else
    munmap(page, pageSize);
#endif
}

} // namespace UlistfmtGuestPointers

void CheckIcuListFormatter() {
    UlistfmtClose::Run();
    UlistfmtCloseResult::Run();
    UlistfmtFormat::Run();
    UlistfmtFormatStringsToResult::Run();
    UlistfmtOpenForType::Run();
    UlistfmtOpenResult::Run();
    UlistfmtResultAsValue::Run();
    UlistfmtLifecycle::Run();
    UlistfmtGuestPointers::Run();
}
