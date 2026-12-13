#pragma once
#include "prx/libc/include/General.hpp"
#include "unicode/utypes.h"
#include <cstdint>
#include <stdexcept>
#include <string>

namespace icu_78 {
class Normalizer2;
class UnicodeSet;
}

namespace Icu {
struct Normalizer2;
}

namespace Icu::Normalizer2Guest {

bool TryFilteredParts(const Icu::Normalizer2* normalizer, const icu_78::Normalizer2*& base,
                      const icu_78::UnicodeSet*& filter);

class Status {
public:
    Status(std::int32_t* error, const char* caller) : guest(error), name(caller) {
        if (!guest) throw std::invalid_argument(name + ": null status");
        std::int32_t value = 0;
        if (!GuestCopyIn_nid_no_patch(&value, guest, sizeof(value))) throw std::invalid_argument(name + ": unreadable status");
        initial = Host(value);
        status = initial;
    }

    UErrorCode& Native() {
        return status;
    }

    void Store() const {
        if (status == initial) return;
        const auto value = static_cast<std::int32_t>(status);
        if (!GuestCopyOut_nid_no_patch(guest, &value, sizeof(value))) throw std::invalid_argument(name + ": unwritable status");
    }

private:
    static UErrorCode Host(std::int32_t value) {
        if (value >= U_ERROR_WARNING_START && value <= U_PLUGIN_DIDNT_SET_LEVEL) return static_cast<UErrorCode>(value);
        return value > U_ZERO_ERROR ? U_ILLEGAL_ARGUMENT_ERROR : U_ZERO_ERROR;
    }

    std::int32_t* guest;
    std::string name;
    UErrorCode initial = U_ZERO_ERROR;
    UErrorCode status = U_ZERO_ERROR;
};

template <typename TResult, typename TCall>
TResult WithStatus(std::int32_t* error, const char* caller, TCall call) {
    Status status(error, caller);
    const TResult result = call(status.Native());
    status.Store();
    return result;
}

}
