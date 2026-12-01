#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libSceIcu/tests/RecoveredSignatureChecks.hpp"
#include <cstdint>
#include <type_traits>

namespace UplrulesTests {

using IcuRecoveredTest::Require;
using IcuRecoveredTest::RequireThrows;

static_assert(std::is_same_v<decltype(&uplrules_close_nid_postfix), void (APS5_VABI*)(UPluralRules*)>);
static_assert(std::is_same_v<decltype(&uplrules_getKeywords_nid_postfix), UEnumeration* (APS5_VABI*)(const UPluralRules*, std::int32_t*)>);
static_assert(std::is_same_v<decltype(&uplrules_openForType_nid_postfix), UPluralRules* (APS5_VABI*)(const char*, std::int32_t, std::int32_t*)>);
static_assert(std::is_same_v<decltype(&uplrules_selectWithFormat_nid_postfix), std::int32_t (APS5_VABI*)(const UPluralRules*, double, const UNumberFormat*, char16_t*, std::int32_t, std::int32_t*)>);

void Run() {
    uplrules_close_nid_postfix(nullptr);

    std::int32_t status = 1;
    Require(uplrules_openForType_nid_postfix("en", 0, &status) == nullptr);
    Require(status == 1);
    Require(uplrules_getKeywords_nid_postfix(nullptr, &status) == nullptr);
    Require(status == 1);

    status = 0;
    Require(uplrules_openForType_nid_postfix("en", 2, &status) == nullptr);
    Require(status == 1);

    status = 0;
    Require(uplrules_getKeywords_nid_postfix(nullptr, &status) == nullptr);
    Require(status == 1);

    status = 0;
    if (auto* pr = uplrules_openForType_nid_postfix("en", 0, &status)) {
        if (auto* kw = uplrules_getKeywords_nid_postfix(pr, &status)) {
            uenum_close_nid_postfix(kw);
        }
        uplrules_close_nid_postfix(pr);
    }

    RequireThrows([] { uplrules_openForType_nid_postfix("en", 0, nullptr); });
}

} // namespace UplrulesTests


void CheckIcuPluralRules() {
    UplrulesTests::Run();
}
