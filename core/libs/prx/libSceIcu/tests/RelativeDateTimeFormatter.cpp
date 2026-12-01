#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libSceIcu/tests/RecoveredSignatureChecks.hpp"
#include <cstdint>
#include <type_traits>

namespace UreldatefmtTests {

using IcuRecoveredTest::Require;
using IcuRecoveredTest::RequireThrows;

static_assert(std::is_same_v<decltype(&ureldatefmt_close_nid_postfix), void (APS5_VABI*)(URelativeDateTimeFormatter*)>);
static_assert(std::is_same_v<decltype(&ureldatefmt_format_nid_postfix), std::int32_t (APS5_VABI*)(const URelativeDateTimeFormatter*, double, std::int32_t, char16_t*, std::int32_t, std::int32_t*)>);
static_assert(std::is_same_v<decltype(&ureldatefmt_formatNumeric_nid_postfix), std::int32_t (APS5_VABI*)(const URelativeDateTimeFormatter*, double, std::int32_t, char16_t*, std::int32_t, std::int32_t*)>);
static_assert(std::is_same_v<decltype(&ureldatefmt_open_nid_postfix), URelativeDateTimeFormatter* (APS5_VABI*)(const char*, UNumberFormat*, std::int32_t, std::int32_t, std::int32_t*)>);

void Run() {
    ureldatefmt_close_nid_postfix(nullptr);

    std::int32_t status = 1;
    Require(ureldatefmt_open_nid_postfix("en", nullptr, 0, 256, &status) == nullptr);
    Require(status == 1);

    status = 0;
    char16_t buf[32]{};
    Require(ureldatefmt_format_nid_postfix(nullptr, 1.0, 0, buf, 32, &status) == 0);
    Require(status == 1);

    status = 0;
    Require(ureldatefmt_formatNumeric_nid_postfix(nullptr, 1.0, 0, buf, 32, &status) == 0);
    Require(status == 1);

    status = 0;
    if (auto* rdt = ureldatefmt_open_nid_postfix("en", nullptr, 0, 256, &status)) {
        ureldatefmt_format_nid_postfix(rdt, -1.0, 4, buf, 32, &status);
        ureldatefmt_close_nid_postfix(rdt);
    }

    RequireThrows([] { ureldatefmt_open_nid_postfix("en", nullptr, 0, 256, nullptr); });
}

} // namespace UreldatefmtTests


void CheckIcuRelativeDateTimeFormatter() {
    UreldatefmtTests::Run();
}
