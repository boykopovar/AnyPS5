#include "prx/libSceIcu/Normalizer2Factories.hpp"
#include "prx/libSceIcu/DataName.hpp"
#include "prx/libSceIcu/Normalizer2Guest.hpp"
#include "prx/libc/include/General.hpp"
#include "normalizer2impl.h"
#include "unicode/normalizer2.h"
#include <cstdint>
#include <string>

namespace {

using Icu::Normalizer2Guest::WithStatus;

const Icu::Normalizer2* Guest(const icu::Normalizer2* normalizer) {
    return reinterpret_cast<const Icu::Normalizer2*>(normalizer);
}

const Icu::Normalizer2Impl* Guest(const icu::Normalizer2Impl* impl) {
    return reinterpret_cast<const Icu::Normalizer2Impl*>(impl);
}

bool BuiltIn(const std::string& name) {
    return name == "nfc" || name == "nfkc" || name == "nfkc_cf";
}

bool KnownMode(std::int32_t mode) {
    return mode >= UNORM2_COMPOSE && mode <= UNORM2_COMPOSE_CONTIGUOUS;
}

}

extern "C" {

const Icu::Normalizer2* APS5_VABI _ZN6icu_6811Normalizer211getInstanceEPKcS2_19UNormalization2ModeR10UErrorCode_nid_postfix(
    const char* package, const char* name, std::int32_t mode, std::int32_t* error) {
    const char* caller = __func__;
    return WithStatus<const Icu::Normalizer2*>(error, caller, [package, name, mode, caller](UErrorCode& status) -> const Icu::Normalizer2* {
        if (U_FAILURE(status)) return nullptr;
        std::string text;
        const char* hostName = Icu::CopyDataName(name, text, status, caller);
        if (U_FAILURE(status)) return nullptr;
        if (hostName && *hostName && (package || !BuiltIn(text))) NotImplemented_nid_no_patch(caller);
        const bool known = KnownMode(mode);
        const auto* normalizer = icu::Normalizer2::getInstance(nullptr, hostName, known ? static_cast<UNormalization2Mode>(mode) : UNORM2_COMPOSE, status);
        return known ? Guest(normalizer) : nullptr;
    });
}

const Icu::Normalizer2* APS5_VABI _ZN6icu_6811Normalizer215getNFKCInstanceER10UErrorCode_nid_postfix(std::int32_t* error) {
    return WithStatus<const Icu::Normalizer2*>(error, __func__, [](UErrorCode& status) {
        return Guest(icu::Normalizer2::getNFKCInstance(status));
    });
}

const Icu::Normalizer2* APS5_VABI _ZN6icu_6811Normalizer215getNFKDInstanceER10UErrorCode_nid_postfix(std::int32_t* error) {
    return WithStatus<const Icu::Normalizer2*>(error, __func__, [](UErrorCode& status) {
        return Guest(icu::Normalizer2::getNFKDInstance(status));
    });
}

const Icu::Normalizer2* APS5_VABI _ZN6icu_6818Normalizer2Factory14getFCCInstanceER10UErrorCode_nid_postfix(std::int32_t* error) {
    return WithStatus<const Icu::Normalizer2*>(error, __func__, [](UErrorCode& status) {
        return Guest(icu::Normalizer2Factory::getFCCInstance(status));
    });
}

const Icu::Normalizer2* APS5_VABI _ZN6icu_6818Normalizer2Factory14getFCDInstanceER10UErrorCode_nid_postfix(std::int32_t* error) {
    return WithStatus<const Icu::Normalizer2*>(error, __func__, [](UErrorCode& status) {
        return Guest(icu::Normalizer2Factory::getFCDInstance(status));
    });
}

const Icu::Normalizer2Impl* APS5_VABI _ZN6icu_6818Normalizer2Factory10getNFCImplER10UErrorCode_nid_postfix(std::int32_t* error) {
    return WithStatus<const Icu::Normalizer2Impl*>(error, __func__, [](UErrorCode& status) {
        return Guest(icu::Normalizer2Factory::getNFCImpl(status));
    });
}

}
