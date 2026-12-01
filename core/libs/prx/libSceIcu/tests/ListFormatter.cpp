#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libSceIcu/tests/RecoveredSignatureChecks.hpp"
#include <cstdint>
#include <type_traits>

namespace UlistfmtClose {

static_assert(std::is_same_v<decltype(&ulistfmt_close_nid_postfix), void (APS5_VABI*)(UListFormatter*)>);

void Run() {
    ulistfmt_close_nid_postfix(nullptr);
    ulistfmt_close_nid_postfix(nullptr);
}

} // namespace UlistfmtClose

namespace UlistfmtCloseResult {

static_assert(std::is_same_v<decltype(&ulistfmt_closeResult_nid_postfix), void (APS5_VABI*)(UFormattedList*)>);

void Run() {
    ulistfmt_closeResult_nid_postfix(nullptr);
    ulistfmt_closeResult_nid_postfix(nullptr);
}

} // namespace UlistfmtCloseResult

namespace UlistfmtFormat {

using IcuRecoveredTest::Require;
using IcuRecoveredTest::RequireThrows;

static_assert(std::is_same_v<decltype(&ulistfmt_format_nid_postfix), std::int32_t (APS5_VABI*)(const UListFormatter*, const char16_t* const[], const std::int32_t*, std::int32_t, char16_t*, std::int32_t, std::int32_t*)>);

void Run() {
    std::int32_t status = 1;
    char16_t out[16]{};
    Require(ulistfmt_format_nid_postfix(nullptr, nullptr, nullptr, 0, out, 16, &status) == -1);
    Require(status == 1);

    status = 0;
    Require(ulistfmt_format_nid_postfix(nullptr, nullptr, nullptr, -1, out, 16, &status) == -1);
    Require(status == 1);

    RequireThrows([] { ulistfmt_format_nid_postfix(nullptr, nullptr, nullptr, 0, nullptr, 0, nullptr); });
}

} // namespace UlistfmtFormat

namespace UlistfmtFormatStringsToResult {

using IcuRecoveredTest::Require;
using IcuRecoveredTest::RequireThrows;

static_assert(std::is_same_v<decltype(&ulistfmt_formatStringsToResult_nid_postfix), void (APS5_VABI*)(const UListFormatter*, const char16_t* const[], const std::int32_t*, std::int32_t, UFormattedList*, std::int32_t*)>);

void Run() {
    std::int32_t status = 1;
    ulistfmt_formatStringsToResult_nid_postfix(nullptr, nullptr, nullptr, 0, nullptr, &status);
    Require(status == 1);

    status = 0;
    ulistfmt_formatStringsToResult_nid_postfix(nullptr, nullptr, nullptr, 0, nullptr, &status);
    Require(status == 1);

    RequireThrows([] { ulistfmt_formatStringsToResult_nid_postfix(nullptr, nullptr, nullptr, 0, nullptr, nullptr); });
}

} // namespace UlistfmtFormatStringsToResult

namespace UlistfmtOpenForType {

using IcuRecoveredTest::Require;
using IcuRecoveredTest::RequireThrows;

static_assert(std::is_same_v<decltype(&ulistfmt_openForType_nid_postfix), UListFormatter* (APS5_VABI*)(const char*, UListFormatterType, UListFormatterWidth, std::int32_t*)>);

void Run() {
    std::int32_t status = 1;
    Require(ulistfmt_openForType_nid_postfix("en", 0, 0, &status) == nullptr);
    Require(status == 1);

    status = 0;
    if (auto* lf = ulistfmt_openForType_nid_postfix("en", 0, 0, &status)) {
        ulistfmt_close_nid_postfix(lf);
    }

    RequireThrows([] { ulistfmt_openForType_nid_postfix("en", 0, 0, nullptr); });
}

} // namespace UlistfmtOpenForType

namespace UlistfmtOpenResult {

using IcuRecoveredTest::Require;
using IcuRecoveredTest::RequireThrows;

static_assert(std::is_same_v<decltype(&ulistfmt_openResult_nid_postfix), UFormattedList* (APS5_VABI*)(std::int32_t*)>);

void Run() {
    std::int32_t status = 1;
    Require(ulistfmt_openResult_nid_postfix(&status) == nullptr);
    Require(status == 1);

    status = 0;
    if (auto* res = ulistfmt_openResult_nid_postfix(&status)) {
        Require(status <= 0);
        ulistfmt_closeResult_nid_postfix(res);
    }

    RequireThrows([] { ulistfmt_openResult_nid_postfix(nullptr); });
}

} // namespace UlistfmtOpenResult

namespace UlistfmtResultAsValue {

using IcuRecoveredTest::Require;
using IcuRecoveredTest::RequireThrows;

static_assert(std::is_same_v<decltype(&ulistfmt_resultAsValue_nid_postfix), const UFormattedValue* (APS5_VABI*)(const UFormattedList*, std::int32_t*)>);

void Run() {
    std::int32_t status = 1;
    Require(ulistfmt_resultAsValue_nid_postfix(nullptr, &status) == nullptr);
    Require(status == 1);

    status = 0;
    Require(ulistfmt_resultAsValue_nid_postfix(nullptr, &status) == nullptr);
    Require(status == 1);

    RequireThrows([] { ulistfmt_resultAsValue_nid_postfix(nullptr, nullptr); });
}

} // namespace UlistfmtResultAsValue


void CheckIcuListFormatter() {
    UlistfmtClose::Run();
    UlistfmtCloseResult::Run();
    UlistfmtFormat::Run();
    UlistfmtFormatStringsToResult::Run();
    UlistfmtOpenForType::Run();
    UlistfmtOpenResult::Run();
    UlistfmtResultAsValue::Run();
}
