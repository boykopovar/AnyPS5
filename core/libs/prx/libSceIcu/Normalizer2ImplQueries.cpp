#include "prx/libSceIcu/Normalizer2ImplQueries.hpp"
#include "prx/libc/include/General.hpp"
#include "normalizer2impl.h"
#include <cstdint>
#include <stdexcept>
#include <string>

namespace {

const icu::Normalizer2Impl& Native(const Icu::Normalizer2Impl* impl, const char* caller) {
    if (!impl) throw std::invalid_argument(std::string(caller) + ": null normalizer data");
    return *reinterpret_cast<const icu::Normalizer2Impl*>(impl);
}

std::int8_t Bool(UBool value) {
    return static_cast<std::int8_t>(value != 0);
}

}

extern "C" {

std::uint8_t APS5_VABI _ZNK6icu_6815Normalizer2Impl21getCCFromYesOrMaybeCPEi_nid_postfix(const Icu::Normalizer2Impl* impl,
                                                                                       std::int32_t c) {
    return Native(impl, __func__).getCCFromYesOrMaybeYesCP(c);
}

std::uint16_t APS5_VABI _ZNK6icu_6815Normalizer2Impl8getFCD16Ei_nid_postfix(const Icu::Normalizer2Impl* impl, std::int32_t c) {
    return Native(impl, __func__).getFCD16(c);
}

std::uint16_t APS5_VABI _ZNK6icu_6815Normalizer2Impl20getFCD16FromNormDataEi_nid_postfix(const Icu::Normalizer2Impl* impl,
                                                                                       std::int32_t c) {
    return Native(impl, __func__).getFCD16FromNormData(c);
}

std::int8_t APS5_VABI _ZNK6icu_6815Normalizer2Impl19hasFCDBoundaryAfterEi_nid_postfix(const Icu::Normalizer2Impl* impl, std::int32_t c) {
    return Bool(Native(impl, __func__).hasFCDBoundaryAfter(c));
}

std::int8_t APS5_VABI _ZNK6icu_6815Normalizer2Impl20hasFCDBoundaryBeforeEi_nid_postfix(const Icu::Normalizer2Impl* impl,
                                                                                     std::int32_t c) {
    return Bool(Native(impl, __func__).hasFCDBoundaryBefore(c));
}

std::int8_t APS5_VABI _ZNK6icu_6815Normalizer2Impl11isCompInertEia_nid_postfix(const Icu::Normalizer2Impl* impl, std::int32_t c,
                                                                             std::int8_t onlyContiguous) {
    return Bool(Native(impl, __func__).isCompInert(c, onlyContiguous != 0));
}

std::int8_t APS5_VABI _ZNK6icu_6815Normalizer2Impl13isDecompInertEi_nid_postfix(const Icu::Normalizer2Impl* impl, std::int32_t c) {
    return Bool(Native(impl, __func__).isDecompInert(c));
}

std::int8_t APS5_VABI _ZNK6icu_6815Normalizer2Impl10isFCDInertEi_nid_postfix(const Icu::Normalizer2Impl* impl, std::int32_t c) {
    return Bool(Native(impl, __func__).isFCDInert(c));
}

std::int8_t APS5_VABI _ZNK6icu_6815Normalizer2Impl31singleLeadMightHaveNonZeroFCD16Ei_nid_postfix(const Icu::Normalizer2Impl* impl,
                                                                                                std::int32_t lead) {
    const auto& native = Native(impl, __func__);
    if (lead < 0 || lead > 0xffff) throw std::invalid_argument(std::string(__func__) + ": lead is not a BMP code unit");
    return Bool(native.singleLeadMightHaveNonZeroFCD16(lead));
}

std::int8_t APS5_VABI _ZNK6icu_6815Normalizer2Impl21isCanonSegmentStarterEi_nid_postfix(const Icu::Normalizer2Impl* impl,
                                                                                      std::int32_t c) {
    const auto& native = Native(impl, __func__);
    UErrorCode status = U_ZERO_ERROR;
    if (!native.ensureCanonIterData(status)) throw std::runtime_error(std::string(__func__) + ": canonical iterator data unavailable");
    return Bool(native.isCanonSegmentStarter(c));
}

}
