#include "prx/libSceIcu/DefaultLocaleName.hpp"
#include "prx/libSceIcu/HostEnumeration.hpp"
#include "prx/libSceIcu/include/LegacyExports.hpp"
#include "unicode/uloc.h"
#include "ulocimp.h"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

constexpr std::size_t LocaleIdLimit = 0x10000;

}

extern "C" {

UEnumeration* APS5_VABI uloc_openKeywords_nid_postfix(const char* localeId, std::int32_t* status) {
    if (!status) return nullptr;
    return Icu::OpenHostEnumeration(
        status,
        [localeId](UErrorCode* local) -> UEnumeration* {
            std::string locale;
            const int savedErrno = errno;
            const int error = localeId ? CopyGuestString_nid_no_patch(localeId, LocaleIdLimit, locale) : 0;
            errno = savedErrno;
            if (error != 0) throw std::invalid_argument("uloc_openKeywords: unreadable or oversized locale ID");
            return uloc_openKeywords(localeId ? locale.c_str() : Icu::DefaultLocaleName(), local);
        },
        __func__);
}

UEnumeration* APS5_VABI uloc_openKeywordList_nid_postfix(const char* keywordList, std::int32_t keywordListSize,
                                                         std::int32_t* status) {
    return Icu::OpenHostEnumeration(
        status,
        [keywordList, keywordListSize](UErrorCode* local) -> UEnumeration* {
            if (keywordListSize < 0 || keywordListSize == std::numeric_limits<std::int32_t>::max())
                throw std::invalid_argument("uloc_openKeywordList: invalid keyword list size");
            std::vector<char> keywords(static_cast<std::size_t>(keywordListSize));
            if (!keywords.empty()) {
                const bool copied = GuestCopyIn_nid_no_patch(keywords.data(), keywordList, keywords.size());
                if (!copied) throw std::invalid_argument("uloc_openKeywordList: unreadable keyword list");
                if (keywords.back() != '\0')
                    throw std::invalid_argument("uloc_openKeywordList: keyword list does not end with a NUL");
            }
            static constexpr char empty[1] = {};
            return uloc_openKeywordList(keywords.empty() ? empty : keywords.data(), keywordListSize, local);
        },
        __func__);
}

}
