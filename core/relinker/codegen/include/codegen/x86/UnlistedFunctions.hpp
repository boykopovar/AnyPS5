#ifndef CODEGEN_X86_UNLISTEDFUNCTIONS_HPP
#define CODEGEN_X86_UNLISTEDFUNCTIONS_HPP

#include <codegen/x86/RedZoneFramer.hpp>
#include <domain/Types.hpp>
#include <cstdint>
#include <vector>

namespace Codegen {

std::vector<RedZoneFunction> FindUnlistedFunctions(
    const std::vector<std::uint8_t>& fileBytes,
    const std::vector<Domain::ProgramHeader>& codeSegments,
    const std::vector<RedZoneFunction>& listed,
    const std::vector<Domain::CodeRange>& data
);

}

#endif
