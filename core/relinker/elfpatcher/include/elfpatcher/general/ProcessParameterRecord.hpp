#ifndef ELFPATCHER_GENERAL_PROCESSPARAMETERRECORD_HPP
#define ELFPATCHER_GENERAL_PROCESSPARAMETERRECORD_HPP

#include <domain/Types.hpp>
#include <elfpatcher/general/ElfConstants.hpp>
#include <cstdint>
#include <utility>
#include <vector>

namespace Elfpatcher {

inline constexpr std::uint64_t kProcessParametersMinimumSize = 0x40;

[[nodiscard]] inline std::vector<Domain::ProgramHeader> WithProcessParameterRecord(std::vector<Domain::ProgramHeader> headers) {
    bool found = false;
    for (const auto& header : headers) {
        if (header.Type != PT_OS_PROCPARAM) continue;
        if (found || header.FileSize < kProcessParametersMinimumSize) throw Domain::RelinkerException("Invalid process parameter segment");
        found = true;
    }
    if (!found) headers.push_back(Domain::ProgramHeader{PT_OS_PROCPARAM, PF_R, 0, 0, 0, 0, 0, 8});
    return headers;
}

}

#endif
