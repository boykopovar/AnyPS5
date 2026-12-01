#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libSceIcu/tests/RecoveredSignatureChecks.hpp"
#include <array>
#include <cstdint>
#include <type_traits>

namespace UdtitvfmtClose {

static_assert(std::is_same_v<decltype(&udtitvfmt_close_nid_postfix), void (APS5_VABI*)(UDateIntervalFormat*)>);

void Run() {
    udtitvfmt_close_nid_postfix(nullptr);
    udtitvfmt_close_nid_postfix(nullptr);
}

} // namespace UdtitvfmtClose

namespace UdtitvfmtCloseResult {

static_assert(std::is_same_v<decltype(&udtitvfmt_closeResult_nid_postfix), void (APS5_VABI*)(UFormattedDateInterval*)>);

void Run() {
    udtitvfmt_closeResult_nid_postfix(nullptr);
    udtitvfmt_closeResult_nid_postfix(nullptr);
}

} // namespace UdtitvfmtCloseResult

namespace UdtitvfmtFormatCalendarToResult {

using IcuRecoveredTest::Require;
using IcuRecoveredTest::RequireThrows;

static_assert(std::is_same_v<decltype(&udtitvfmt_formatCalendarToResult_nid_postfix), void (APS5_VABI*)(const UDateIntervalFormat*, UCalendar*, UCalendar*, UFormattedDateInterval*, std::int32_t*)>);

void Run() {
    std::int32_t status = 1;
    udtitvfmt_formatCalendarToResult_nid_postfix(nullptr, nullptr, nullptr, nullptr, &status);
    Require(status == 1);

    status = 0;
    udtitvfmt_formatCalendarToResult_nid_postfix(nullptr, nullptr, nullptr, nullptr, &status);
    Require(status == 1);

    RequireThrows([] { udtitvfmt_formatCalendarToResult_nid_postfix(nullptr, nullptr, nullptr, nullptr, nullptr); });
}

} // namespace UdtitvfmtFormatCalendarToResult

namespace UdtitvfmtFormatToResult {

using IcuRecoveredTest::Require;
using IcuRecoveredTest::RequireThrows;

static_assert(std::is_same_v<decltype(&udtitvfmt_formatToResult_nid_postfix), void (APS5_VABI*)(const UDateIntervalFormat*, double, double, UFormattedDateInterval*, std::int32_t*)>);

void Run() {
    std::int32_t status = 1;
    udtitvfmt_formatToResult_nid_postfix(nullptr, 0.0, 1.0, nullptr, &status);
    Require(status == 1);

    status = 0;
    udtitvfmt_formatToResult_nid_postfix(nullptr, 0.0, 1.0, nullptr, &status);
    Require(status == 1);

    RequireThrows([] { udtitvfmt_formatToResult_nid_postfix(nullptr, 0.0, 0.0, nullptr, nullptr); });
}

} // namespace UdtitvfmtFormatToResult

namespace UdtitvfmtOpen {

using IcuRecoveredTest::Require;
using IcuRecoveredTest::RequireThrows;

static_assert(std::is_same_v<decltype(&udtitvfmt_open_nid_postfix), UDateIntervalFormat* (APS5_VABI*)(const char*, const char16_t*, std::int32_t, const char16_t*, std::int32_t, std::int32_t*)>);

void Run() {
    std::int32_t status = 1;
    Require(udtitvfmt_open_nid_postfix("en_US", u"yMMMd", 5, nullptr, 0, &status) == nullptr);
    Require(status == 1);

    status = 0;
    Require(udtitvfmt_open_nid_postfix("en_US", nullptr, 1, nullptr, 0, &status) == nullptr);
    Require(status == 1);

    status = 0;
    if (auto* dif = udtitvfmt_open_nid_postfix("en_US", u"yMMMd", 5, nullptr, 0, &status)) {
        udtitvfmt_close_nid_postfix(dif);
    }

    RequireThrows([] { udtitvfmt_open_nid_postfix("en_US", u"yMMMd", 5, nullptr, 0, nullptr); });
}

} // namespace UdtitvfmtOpen

namespace UdtitvfmtOpenResult {

using IcuRecoveredTest::Require;
using IcuRecoveredTest::RequireThrows;

static_assert(std::is_same_v<decltype(&udtitvfmt_openResult_nid_postfix), UFormattedDateInterval* (APS5_VABI*)(std::int32_t*)>);

void Run() {
    std::int32_t status = 1;
    Require(udtitvfmt_openResult_nid_postfix(&status) == nullptr);
    Require(status == 1);

    status = 0;
    if (auto* res = udtitvfmt_openResult_nid_postfix(&status)) {
        Require(status <= 0);
        udtitvfmt_closeResult_nid_postfix(res);
    }

    RequireThrows([] { udtitvfmt_openResult_nid_postfix(nullptr); });
}

} // namespace UdtitvfmtOpenResult

namespace UdtitvfmtResultAsValue {

using IcuRecoveredTest::Require;
using IcuRecoveredTest::RequireThrows;

static_assert(std::is_same_v<decltype(&udtitvfmt_resultAsValue_nid_postfix), const UFormattedValue* (APS5_VABI*)(const UFormattedDateInterval*, std::int32_t*)>);

void Run() {
    std::int32_t status = 1;
    Require(udtitvfmt_resultAsValue_nid_postfix(nullptr, &status) == nullptr);
    Require(status == 1);

    status = 0;
    Require(udtitvfmt_resultAsValue_nid_postfix(nullptr, &status) == nullptr);
    Require(status == 1);

    RequireThrows([] { udtitvfmt_resultAsValue_nid_postfix(nullptr, nullptr); });
}

} // namespace UdtitvfmtResultAsValue


void CheckIcuDateIntervalFormat() {
    UdtitvfmtClose::Run();
    UdtitvfmtCloseResult::Run();
    UdtitvfmtFormatCalendarToResult::Run();
    UdtitvfmtFormatToResult::Run();
    UdtitvfmtOpen::Run();
    UdtitvfmtOpenResult::Run();
    UdtitvfmtResultAsValue::Run();
}
