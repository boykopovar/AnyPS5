#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libSceIcu/tests/RecoveredSignatureChecks.hpp"
#include <cstdint>
#include <type_traits>

namespace UnumsysTests {

using IcuRecoveredTest::Require;
using IcuRecoveredTest::RequireThrows;

static_assert(std::is_same_v<decltype(&unumsys_close_nid_postfix), void (APS5_VABI*)(UNumberingSystem*)>);
static_assert(std::is_same_v<decltype(&unumsys_getName_nid_postfix), const char* (APS5_VABI*)(const UNumberingSystem*)>);
static_assert(std::is_same_v<decltype(&unumsys_isAlgorithmic_nid_postfix), std::int8_t (APS5_VABI*)(const UNumberingSystem*)>);
static_assert(std::is_same_v<decltype(&unumsys_open_nid_postfix), UNumberingSystem* (APS5_VABI*)(const char*, std::int32_t*)>);
static_assert(std::is_same_v<decltype(&unumsys_openAvailableNames_nid_postfix), UEnumeration* (APS5_VABI*)(std::int32_t*)>);
static_assert(std::is_same_v<decltype(&unumsys_openByName_nid_postfix), UNumberingSystem* (APS5_VABI*)(const char*, std::int32_t*)>);

void Run() {
    unumsys_close_nid_postfix(nullptr);

    std::int32_t status = 1;
    Require(unumsys_open_nid_postfix("en", &status) == nullptr);
    Require(status == 1);
    Require(unumsys_openByName_nid_postfix("latn", &status) == nullptr);
    Require(status == 1);
    Require(unumsys_openAvailableNames_nid_postfix(&status) == nullptr);
    Require(status == 1);

    status = 0;
    if (auto* ns = unumsys_open_nid_postfix("en", &status)) {
        Require(unumsys_getName_nid_postfix(ns) != nullptr);
        unumsys_close_nid_postfix(ns);
    }

    RequireThrows([] { unumsys_open_nid_postfix("en", nullptr); });
}

} // namespace UnumsysTests


void CheckIcuNumberingSystem() {
    UnumsysTests::Run();
}
