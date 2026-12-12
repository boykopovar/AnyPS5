#include <codegen/x86/DecodedInstruction.hpp>

namespace Codegen {

std::size_t DecodedInstruction::_skipPrefixesAndRex(
    bool* outHasOperandSizePrefix,
    bool* outHasRepnePrefix,
    bool* outHasRepPrefix
) const {
    const auto [pos, flags] = _scanPrefixes();
    *outHasOperandSizePrefix = (flags & Detail::kPrefixOperandSize) != 0;
    *outHasRepnePrefix = (flags & Detail::kPrefixRepne) != 0;
    *outHasRepPrefix = (flags & Detail::kPrefixRep) != 0;
    return pos;
}

}
