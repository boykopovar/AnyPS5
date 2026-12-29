#include "prx/libSceIcu/IdnaBackend.hpp"
#include "unicode/idna.h"
#include "unicode/unistr.h"
#include <cstdint>
#include <string>

namespace {

using Convert = icu::UnicodeString& (icu::IDNA::*)(const icu::UnicodeString&, icu::UnicodeString&, icu::IDNAInfo&,
                                                   UErrorCode&) const;

Icu::IdnaBackend::Conversion Run(const void* idna, const std::u16string& name, std::int32_t* status, Convert convert) {
    auto local = static_cast<UErrorCode>(*status);
    const icu::UnicodeString source(name.data(), static_cast<std::int32_t>(name.size()));
    icu::UnicodeString destination;
    icu::IDNAInfo info;
    if (source.isBogus()) {
        local = U_MEMORY_ALLOCATION_ERROR;
    } else {
        (static_cast<const icu::IDNA*>(idna)->*convert)(source, destination, info, local);
        if (destination.isBogus() && U_SUCCESS(local)) local = U_ILLEGAL_ARGUMENT_ERROR;
    }
    Icu::IdnaBackend::Conversion result;
    if (!destination.isBogus()) {
        result.text.assign(destination.getBuffer(), static_cast<std::size_t>(destination.length()));
    }
    result.errors = info.getErrors();
    result.transitionalDifferent = info.isTransitionalDifferent();
    *status = static_cast<std::int32_t>(local);
    return result;
}

}

namespace Icu::IdnaBackend {

void* OpenUts46(std::uint32_t options, std::int32_t* status) {
    auto local = static_cast<UErrorCode>(*status);
    icu::IDNA* idna = icu::IDNA::createUTS46Instance(options, local);
    *status = static_cast<std::int32_t>(local);
    return idna;
}

void Close(void* idna) {
    delete static_cast<icu::IDNA*>(idna);
}

Conversion NameToAscii(const void* idna, const std::u16string& name, std::int32_t* status) {
    return Run(idna, name, status, &icu::IDNA::nameToASCII);
}

Conversion NameToUnicode(const void* idna, const std::u16string& name, std::int32_t* status) {
    return Run(idna, name, status, &icu::IDNA::nameToUnicode);
}

}
