#pragma once
#include "prx/libc/include/General.hpp"
#include "unicode/utypes.h"
#include <cstdint>
#include <stdexcept>
#include <string>

namespace Icu::Normalizer2Guest {

class Status {
public:
    Status(std::int32_t* error, const char* caller) : guest(error), name(caller) {
        if (!guest) throw std::invalid_argument(name + ": null status");
        std::int32_t value = 0;
        if (!GuestCopyIn_nid_no_patch(&value, guest, sizeof(value))) throw std::invalid_argument(name + ": unreadable status");
        initial = value;
        status = static_cast<UErrorCode>(value);
    }

    UErrorCode& Native() {
        return status;
    }

    void Store() const {
        const auto value = static_cast<std::int32_t>(status);
        if (value == initial) return;
        if (!GuestCopyOut_nid_no_patch(guest, &value, sizeof(value))) throw std::invalid_argument(name + ": unwritable status");
    }

private:
    std::int32_t* guest;
    std::string name;
    std::int32_t initial = 0;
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
