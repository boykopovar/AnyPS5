#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libSceIcu/tests/RecoveredSignatureChecks.hpp"
#include <cstdint>
#include <type_traits>

namespace UfmtvalTests {

using IcuRecoveredTest::Require;
using IcuRecoveredTest::RequireThrows;

static_assert(std::is_same_v<decltype(&ufmtval_getString_nid_postfix), const char16_t* (APS5_VABI*)(const UFormattedValue*, std::int32_t*, std::int32_t*)>);
static_assert(std::is_same_v<decltype(&ufmtval_nextPosition_nid_postfix), std::int8_t (APS5_VABI*)(const UFormattedValue*, UConstrainedFieldPosition*, std::int32_t*)>);

void Run() {
    std::int32_t status = 1;
    std::int32_t length = 0;
    Require(ufmtval_getString_nid_postfix(nullptr, &length, &status) == nullptr);
    Require(status == 1);
    Require(ufmtval_nextPosition_nid_postfix(nullptr, nullptr, &status) == 0);
    Require(status == 1);

    status = 0;
    Require(ufmtval_getString_nid_postfix(nullptr, &length, &status) == nullptr);
    Require(status == 1);

    status = 0;
    Require(ufmtval_nextPosition_nid_postfix(nullptr, nullptr, &status) == 0);
    Require(status == 1);

    RequireThrows([] { ufmtval_getString_nid_postfix(nullptr, nullptr, nullptr); });
    RequireThrows([] { ufmtval_nextPosition_nid_postfix(nullptr, nullptr, nullptr); });
}

} // namespace UfmtvalTests


void CheckIcuFormattedValue() {
    UfmtvalTests::Run();
}
