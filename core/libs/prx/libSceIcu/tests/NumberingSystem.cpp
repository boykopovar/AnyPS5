#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libSceIcu/tests/RecoveredSignatureChecks.hpp"
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <source_location>
#include <stdexcept>
#include <type_traits>

namespace UnumsysClose {

using IcuRecoveredTest::Require;

static_assert(std::is_same_v<decltype(&unumsys_close_nid_postfix), void (APS5_VABI*)(UNumberingSystem*)>);

namespace {

void CheckNonNullThrows(UNumberingSystem* unumsys) {
    try {
        unumsys_close_nid_postfix(unumsys);
    } catch (const std::runtime_error&) {
        return;
    }
    Require(false, "a non-null numbering system did not throw");
}

} // namespace

void Run() {
    unumsys_close_nid_postfix(nullptr);
    void (APS5_VABI* closeFn)(UNumberingSystem*) = &unumsys_close_nid_postfix;
    closeFn(nullptr);

    alignas(8) std::array<std::uint8_t, 64> storage{};
    storage.fill(0xa5);
    const auto expected = storage;
    CheckNonNullThrows(reinterpret_cast<UNumberingSystem*>(storage.data()));
    Require(storage == expected, "closing an unsupported handle must not modify caller memory");
    CheckNonNullThrows(reinterpret_cast<UNumberingSystem*>(std::uintptr_t{1}));
}

} // namespace UnumsysClose

namespace UnumsysGetName {

using IcuRecoveredTest::Filler;
using IcuRecoveredTest::Require;
using IcuRecoveredTest::RequireThrows;
using IcuRecoveredTest::Unchanged;

static_assert(std::is_same_v<decltype(&unumsys_getName_nid_postfix), const char* (APS5_VABI*)(const UNumberingSystem*)>);

void Run() {
    const auto storage = Filler();
    const auto unumsys = reinterpret_cast<const UNumberingSystem*>(storage.data());
    RequireThrows([&] { unumsys_getName_nid_postfix(unumsys); });
    RequireThrows([] { unumsys_getName_nid_postfix(nullptr); });
    Require(Unchanged(storage));
}

} // namespace UnumsysGetName

namespace UnumsysIsAlgorithmic {

using IcuRecoveredTest::Filler;
using IcuRecoveredTest::Require;
using IcuRecoveredTest::RequireThrows;
using IcuRecoveredTest::Unchanged;

static_assert(std::is_same_v<decltype(&unumsys_isAlgorithmic_nid_postfix), std::int8_t (APS5_VABI*)(const UNumberingSystem*)>);

void Run() {
    const auto storage = Filler();
    const auto unumsys = reinterpret_cast<const UNumberingSystem*>(storage.data());
    RequireThrows([&] { unumsys_isAlgorithmic_nid_postfix(unumsys); });
    RequireThrows([] { unumsys_isAlgorithmic_nid_postfix(nullptr); });
    Require(Unchanged(storage));
}

} // namespace UnumsysIsAlgorithmic

namespace UnumsysOpen {

using IcuRecoveredTest::Filler;
using IcuRecoveredTest::Require;
using IcuRecoveredTest::RequireNoThrow;
using IcuRecoveredTest::RequireThrows;
using IcuRecoveredTest::Unchanged;

static_assert(std::is_same_v<decltype(&unumsys_open_nid_postfix), UNumberingSystem* (APS5_VABI*)(const char*, std::int32_t*)>);

void Run() {
    const std::array<std::int32_t, 7> failing{1, 2, 7, 15, 16, 27, 0x7fffffff};
    const std::array<std::int32_t, 4> passing{0, -128, -124, -1};
    for (const auto incoming : failing) {
        std::int32_t status = incoming;
        Require(unumsys_open_nid_postfix("en", &status) == nullptr);
        Require(status == incoming);

        status = incoming;
        Require(unumsys_open_nid_postfix(nullptr, &status) == nullptr);
        Require(status == incoming);
    }

    for (const auto incoming : passing) {
        std::int32_t status = incoming;
        auto* english = unumsys_open_nid_postfix("en", &status);
        Require(english != nullptr && status <= 0);
        unumsys_close_nid_postfix(english);

        status = incoming;
        auto* hanidec = unumsys_open_nid_postfix("en@numbers=hanidec", &status);
        Require(hanidec != nullptr && status <= 0);
        unumsys_close_nid_postfix(hanidec);
    }

    RequireThrows([&] { unumsys_open_nid_postfix("en", nullptr); });
}

} // namespace UnumsysOpen

namespace UnumsysOpenByName {

using IcuRecoveredTest::Filler;
using IcuRecoveredTest::Require;
using IcuRecoveredTest::RequireNoThrow;
using IcuRecoveredTest::RequireThrows;
using IcuRecoveredTest::Unchanged;

static_assert(std::is_same_v<decltype(&unumsys_openByName_nid_postfix), UNumberingSystem* (APS5_VABI*)(const char*, std::int32_t*)>);

void Run() {
    const std::array<std::int32_t, 7> failing{1, 2, 7, 15, 16, 27, 0x7fffffff};
    const std::array<std::int32_t, 4> passing{0, -128, -124, -1};
    for (const auto incoming : failing) {
        std::int32_t status = incoming;
        Require(unumsys_openByName_nid_postfix("latn", &status) == nullptr);
        Require(status == incoming);

        status = incoming;
        Require(unumsys_openByName_nid_postfix(nullptr, &status) == nullptr);
        Require(status == incoming);
    }

    for (const auto incoming : passing) {
        std::int32_t status = incoming;
        auto* latn = unumsys_openByName_nid_postfix("latn", &status);
        Require(latn != nullptr && status <= 0);
        unumsys_close_nid_postfix(latn);

        status = incoming;
        Require(unumsys_openByName_nid_postfix("", &status) == nullptr);
        Require(status == 16);

        status = incoming;
        Require(unumsys_openByName_nid_postfix(nullptr, &status) == nullptr);
        Require(status == 16);
    }

    RequireThrows([&] { unumsys_openByName_nid_postfix("latn", nullptr); });
}

} // namespace UnumsysOpenByName

namespace UnumsysOpenAvailableNames {

using IcuRecoveredTest::Require;
using IcuRecoveredTest::RequireThrows;

static_assert(std::is_same_v<decltype(&unumsys_openAvailableNames_nid_postfix), UEnumeration* (APS5_VABI*)(std::int32_t*)>);

void Run() {
    const std::array<std::int32_t, 7> failing{1, 2, 7, 15, 16, 27, 0x7fffffff};
    const std::array<std::int32_t, 4> passing{0, -128, -124, -1};
    for (const auto incoming : failing) {
        std::int32_t status = incoming;
        Require(unumsys_openAvailableNames_nid_postfix(&status) == nullptr);
        Require(status == incoming);
    }

    for (const auto incoming : passing) {
        std::int32_t status = incoming;
        auto* names = unumsys_openAvailableNames_nid_postfix(&status);
        Require(names != nullptr && status <= 0);
        uenum_close_nid_postfix(names);
    }

    RequireThrows([&] { unumsys_openAvailableNames_nid_postfix(nullptr); });
}

} // namespace UnumsysOpenAvailableNames

namespace UnumsysHeap {

void* APS5_VABI Allocate(const void*, std::size_t size) {
    return std::malloc(size);
}

void* APS5_VABI Reallocate(const void*, void* memory, std::size_t size) {
    return std::realloc(memory, size);
}

void APS5_VABI Release(const void*, void* memory) {
    std::free(memory);
}

} // namespace UnumsysHeap

void CheckIcuNumberingSystem() {
    std::int32_t status = 0;
    u_cleanup_nid_postfix();
    u_setMemoryFunctions_nid_postfix(nullptr, UnumsysHeap::Allocate, UnumsysHeap::Reallocate,
                                     UnumsysHeap::Release, &status);
    IcuRecoveredTest::Require(status == 0, "install a guest allocator for numbering system enumerations");
    UnumsysClose::Run();
    UnumsysGetName::Run();
    UnumsysIsAlgorithmic::Run();
    UnumsysOpen::Run();
    UnumsysOpenAvailableNames::Run();
    UnumsysOpenByName::Run();
    u_cleanup_nid_postfix();
}
