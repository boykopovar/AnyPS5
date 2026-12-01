#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libSceIcu/tests/RecoveredSignatureChecks.hpp"
#include <cstdint>
#include <type_traits>

namespace UldnTests {

using IcuRecoveredTest::Require;
using IcuRecoveredTest::RequireThrows;

static_assert(std::is_same_v<decltype(&uldn_close_nid_postfix), void (APS5_VABI*)(ULocaleDisplayNames*)>);
static_assert(std::is_same_v<decltype(&uldn_keyValueDisplayName_nid_postfix), std::int32_t (APS5_VABI*)(const ULocaleDisplayNames*, const char*, const char*, char16_t*, std::int32_t, std::int32_t*)>);
static_assert(std::is_same_v<decltype(&uldn_localeDisplayName_nid_postfix), std::int32_t (APS5_VABI*)(const ULocaleDisplayNames*, const char*, char16_t*, std::int32_t, std::int32_t*)>);
static_assert(std::is_same_v<decltype(&uldn_openForContext_nid_postfix), ULocaleDisplayNames* (APS5_VABI*)(const char*, std::int32_t*, std::int32_t, std::int32_t*)>);
static_assert(std::is_same_v<decltype(&uldn_regionDisplayName_nid_postfix), std::int32_t (APS5_VABI*)(const ULocaleDisplayNames*, const char*, char16_t*, std::int32_t, std::int32_t*)>);
static_assert(std::is_same_v<decltype(&uldn_scriptDisplayName_nid_postfix), std::int32_t (APS5_VABI*)(const ULocaleDisplayNames*, const char*, char16_t*, std::int32_t, std::int32_t*)>);

void Run() {
    uldn_close_nid_postfix(nullptr);

    std::int32_t status = 1;
    Require(uldn_openForContext_nid_postfix("en", nullptr, 0, &status) == nullptr);
    Require(status == 1);

    status = 0;
    char16_t buf[32]{};
    Require(uldn_localeDisplayName_nid_postfix(nullptr, "en", buf, 32, &status) == 0);
    Require(status == 1);

    status = 0;
    if (auto* ldn = uldn_openForContext_nid_postfix("en", nullptr, 0, &status)) {
        uldn_localeDisplayName_nid_postfix(ldn, "fr", buf, 32, &status);
        uldn_close_nid_postfix(ldn);
    }

    RequireThrows([] { uldn_openForContext_nid_postfix("en", nullptr, 0, nullptr); });
}

} // namespace UldnTests


void CheckIcuLocaleDisplayNames() {
    UldnTests::Run();
}
