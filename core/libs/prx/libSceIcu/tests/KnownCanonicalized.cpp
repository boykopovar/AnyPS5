#include "prx/libSceIcu/KnownCanonicalized.hpp"
#include "ulocimp.h"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <iterator>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace {

static_assert(std::is_same_v<decltype(&ulocimp_getKnownCanonicalizedLocaleForTest_nid_postfix),
                             const char* const* (APS5_VABI*)(std::int32_t*)>);

constexpr std::string_view Icu68KnownCanonicalized[] = {
    "c",
    "af", "af_ZA", "am", "am_ET", "ar", "ar_001", "as", "as_IN", "az", "az_AZ",
    "be", "be_BY", "bg", "bg_BG", "bn", "bn_IN", "bs", "bs_BA", "ca", "ca_ES",
    "cs", "cs_CZ", "cy", "cy_GB", "da", "da_DK", "de", "de_DE", "el", "el_GR",
    "en", "en_GB", "en_US", "es", "es_419", "es_ES", "et", "et_EE", "eu",
    "eu_ES", "fa", "fa_IR", "fi", "fi_FI", "fil", "fil_PH", "fr", "fr_FR",
    "ga", "ga_IE", "gl", "gl_ES", "gu", "gu_IN", "he", "he_IL", "hi", "hi_IN",
    "hr", "hr_HR", "hu", "hu_HU", "hy", "hy_AM", "id", "id_ID", "is", "is_IS",
    "it", "it_IT", "ja", "ja_JP", "jv", "jv_ID", "ka", "ka_GE", "kk", "kk_KZ",
    "km", "km_KH", "kn", "kn_IN", "ko", "ko_KR", "ky", "ky_KG", "lo", "lo_LA",
    "lt", "lt_LT", "lv", "lv_LV", "mk", "mk_MK", "ml", "ml_IN", "mn", "mn_MN",
    "mr", "mr_IN", "ms", "ms_MY", "my", "my_MM", "nb", "nb_NO", "ne", "ne_NP",
    "nl", "nl_NL", "or", "or_IN", "pa", "pa_IN", "pl", "pl_PL", "ps", "ps_AF",
    "pt", "pt_BR", "pt_PT", "ro", "ro_RO", "ru", "ru_RU", "sd", "sd_IN", "si",
    "si_LK", "sk", "sk_SK", "sl", "sl_SI", "so", "so_SO", "sq", "sq_AL", "sr",
    "sr_Cyrl_RS", "sr_Latn", "sr_RS", "sv", "sv_SE", "sw", "sw_TZ", "ta",
    "ta_IN", "te", "te_IN", "th", "th_TH", "tk", "tk_TM", "tr", "tr_TR", "uk",
    "uk_UA", "ur", "ur_PK", "uz", "uz_UZ", "vi", "vi_VN", "yue", "yue_Hant",
    "yue_Hant_HK", "yue_HK", "zh", "zh_CN", "zh_Hans", "zh_Hans_CN", "zh_Hant",
    "zh_Hant_TW", "zh_TW", "zu", "zu_ZA"
};

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "guest ICU known canonicalized locale test failed: %s\n", message);
    std::abort();
}

template<typename TAction>
void RequireFault(TAction action, const char* message) {
    try {
        action();
    } catch (const std::exception& error) {
        Require(std::string_view(error.what()).starts_with(
                    "ulocimp_getKnownCanonicalizedLocaleForTest_nid_postfix called with an input the console module faults on"),
                message);
        return;
    }
    Require(false, message);
}

}

int main() {
    std::int32_t length = -7;
    const char* const* locales = ulocimp_getKnownCanonicalizedLocaleForTest_nid_postfix(&length);
    Require(locales != nullptr, "returns the table");
    Require(length == 177, "ICU 68.2 lists 177 locales");
    for (std::size_t index = 0; index < std::size(Icu68KnownCanonicalized); ++index)
        Require(locales[index] != nullptr && locales[index] == Icu68KnownCanonicalized[index], "entries match ICU 68.2 in order");

    length = 0;
    Require(ulocimp_getKnownCanonicalizedLocaleForTest_nid_postfix(&length) == locales && length == 177,
            "a second call returns the same table");

    std::int32_t hostLength = 0;
    const char* const* hostLocales = ulocimp_getKnownCanonicalizedLocaleForTest(hostLength);
    std::vector<std::string_view> withoutNo;
    for (std::int32_t index = 0; index < hostLength; ++index)
        if (std::string_view(hostLocales[index]) != "no") withoutNo.emplace_back(hostLocales[index]);
    Require(hostLength == 178 && withoutNo.size() == 177, "ICU 78.1 adds only no");
    for (std::size_t index = 0; index < withoutNo.size(); ++index)
        Require(withoutNo[index] == locales[index], "ICU 78.1 keeps the other entries in order");

    RequireFault([] { ulocimp_getKnownCanonicalizedLocaleForTest_nid_postfix(nullptr); }, "null length faults");
    RequireFault([] { ulocimp_getKnownCanonicalizedLocaleForTest_nid_postfix(reinterpret_cast<std::int32_t*>(std::uintptr_t{8})); },
                 "unwritable length faults");

    std::puts("guest ICU known canonicalized locale tests passed");
}
