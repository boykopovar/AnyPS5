#ifndef CODEGEN_X86_XSAVELOWERING_HPP
#define CODEGEN_X86_XSAVELOWERING_HPP

#include <codegen/x86/StubBodyBuilder.hpp>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace Codegen {

struct XsaveOperands {
    bool Wide;
    MemoryOperand Memory;
    std::vector<std::uint8_t> Instruction;
    std::size_t DisplacementOffset;
};

[[nodiscard]] std::optional<XsaveOperands> DecodeXsavec(const std::uint8_t* data, std::size_t length);
[[nodiscard]] std::optional<XsaveOperands> DecodeXrstor(const std::uint8_t* data, std::size_t length);
void EmitXsavec(StubBodyBuilder& body, const XsaveOperands& operands);
void EmitXrstor(StubBodyBuilder& body, const XsaveOperands& operands);

}

#endif
