#include "prx/libSceIcu/FilteredNormalizerChecks.hpp"
#include "prx/libSceIcu/Normalizer2Guest.hpp"
#include "prx/libc/include/General.hpp"
#include "unicode/normalizer2.h"
#include "unicode/stringpiece.h"
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

const icu::FilteredNormalizer2* Filtered(const Icu::Normalizer2* normalizer, const char* caller) {
    if (!normalizer) throw std::invalid_argument(std::string(caller) + ": null normalizer");
    const auto* filtered = dynamic_cast<const icu::FilteredNormalizer2*>(reinterpret_cast<const icu::Normalizer2*>(normalizer));
    if (!filtered) NotImplemented_nid_no_patch("FilteredNormalizer2: normalizer that is not filtered");
    return filtered;
}

}

extern "C" {

std::uint8_t APS5_VABI _ZNK6icu_6819FilteredNormalizer217getCombiningClassEi_nid_postfix(const Icu::Normalizer2* normalizer,
                                                                                        std::int32_t character) {
    return Filtered(normalizer, __func__)->icu::FilteredNormalizer2::getCombiningClass(character);
}

std::int8_t APS5_VABI _ZNK6icu_6819FilteredNormalizer216hasBoundaryAfterEi_nid_postfix(const Icu::Normalizer2* normalizer,
                                                                                     std::int32_t character) {
    return static_cast<std::int8_t>(Filtered(normalizer, __func__)->icu::FilteredNormalizer2::hasBoundaryAfter(character));
}

std::int8_t APS5_VABI _ZNK6icu_6819FilteredNormalizer216isNormalizedUTF8ENS_11StringPieceER10UErrorCode_nid_postfix(
    const Icu::Normalizer2* normalizer, const char* data, std::int32_t length, std::int32_t* error) {
    const char* caller = __func__;
    const auto* filtered = Filtered(normalizer, caller);
    return Icu::Normalizer2Guest::WithStatus<std::int8_t>(error, caller, [filtered, data, length, caller](UErrorCode& status) {
        if (U_FAILURE(status)) return std::int8_t{0};
        std::vector<char> bytes(length > 0 ? static_cast<std::size_t>(length) : 0);
        if (!bytes.empty() && !GuestCopyIn_nid_no_patch(bytes.data(), data, bytes.size()))
            throw std::invalid_argument(std::string(caller) + ": unreadable text");
        const icu::StringPiece text(bytes.empty() ? data : bytes.data(), length);
        return static_cast<std::int8_t>(filtered->icu::FilteredNormalizer2::isNormalizedUTF8(text, status));
    });
}

}
