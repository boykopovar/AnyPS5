#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libSceIcu/tests/RecoveredSignatureChecks.hpp"
#include <cstdint>
#include <type_traits>

namespace UdatpgTests {

using IcuRecoveredTest::Require;
using IcuRecoveredTest::RequireThrows;

static_assert(std::is_same_v<decltype(&udatpg_close_nid_postfix), void (APS5_VABI*)(UDateTimePatternGenerator*)>);
static_assert(std::is_same_v<decltype(&udatpg_open_nid_postfix), UDateTimePatternGenerator* (APS5_VABI*)(const char*, std::int32_t*)>);
static_assert(std::is_same_v<decltype(&udatpg_getBestPattern_nid_postfix), std::int32_t (APS5_VABI*)(UDateTimePatternGenerator*, const char16_t*, std::int32_t, char16_t*, std::int32_t, std::int32_t*)>);
static_assert(std::is_same_v<decltype(&udatpg_getBestPatternWithOptions_nid_postfix), std::int32_t (APS5_VABI*)(UDateTimePatternGenerator*, const char16_t*, std::int32_t, UDateTimePatternMatchOptions, char16_t*, std::int32_t, std::int32_t*)>);
static_assert(std::is_same_v<decltype(&udatpg_getFieldDisplayName_nid_postfix), std::int32_t (APS5_VABI*)(const UDateTimePatternGenerator*, std::int32_t, std::int32_t, char16_t*, std::int32_t, std::int32_t*)>);
static_assert(std::is_same_v<decltype(&udatpg_getSkeleton_nid_postfix), std::int32_t (APS5_VABI*)(UDateTimePatternGenerator*, const char16_t*, std::int32_t, char16_t*, std::int32_t, std::int32_t*)>);

void Run() {
    udatpg_close_nid_postfix(nullptr);

    std::int32_t status = 1;
    Require(udatpg_open_nid_postfix("en", &status) == nullptr);
    Require(status == 1);

    status = 0;
    if (auto* dtpg = udatpg_open_nid_postfix("en", &status)) {
        char16_t buf[32]{};
        udatpg_getBestPattern_nid_postfix(dtpg, u"yMMMd", 5, buf, 32, &status);
        udatpg_close_nid_postfix(dtpg);
    }

    status = 0;
    Require(udatpg_getBestPattern_nid_postfix(nullptr, nullptr, 1, nullptr, 0, &status) == 0);
    Require(status == 1);

    RequireThrows([] { udatpg_open_nid_postfix("en", nullptr); });
}

} // namespace UdatpgTests


void CheckIcuDateTimePatternGenerator() {
    UdatpgTests::Run();
}
