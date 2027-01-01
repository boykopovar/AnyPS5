#ifndef CORE_SHADER_RECOMPILIER_RDNADECODER_INCLUDE_RDNADECODER_RDNAINSTRUCTIONDECODER_HPP
#define CORE_SHADER_RECOMPILIER_RDNADECODER_INCLUDE_RDNADECODER_RDNAINSTRUCTIONDECODER_HPP

#include "RdnaDecoder/RdnaProgram.hpp"
#include <cstdint>
#include <optional>
#include <span>
#include <string>

namespace ShaderRecompiler {

inline constexpr std::uint32_t SharedApertureHigh = 0x80000000u;
inline constexpr std::uint32_t PrivateApertureHigh = 0x70000000u;

class RdnaInstructionDecoder {
public:
    [[nodiscard]] RdnaProgram Decode(std::span<const std::uint32_t> code) const;

private:
    [[nodiscard]] RdnaInstruction decodeAt(std::span<const std::uint32_t> code, std::uint32_t wordIndex) const;
};

RdnaInstructionFamily GetRdnaInstructionFamily(std::uint32_t word);
RdnaInstruction DecodeRdnaInstruction(std::uint32_t programCounter, std::span<const std::uint32_t> code, std::uint32_t wordIndex);
RdnaInstruction DecodeRdnaEncodedInstruction(std::uint32_t programCounter, std::span<const std::uint32_t> code, std::uint32_t wordIndex);
RdnaInstruction DecodeGcnInstruction(std::uint32_t programCounter, std::span<const std::uint32_t> code, std::uint32_t wordIndex);
void SetGcnGuestShaders(bool enabled);
bool GcnGuestShaders();
std::optional<bool> ExchangeThreadGcnGuestShadersOverride(std::optional<bool> value);

class ScopedGcnGuestShadersOverride {
public:
    explicit ScopedGcnGuestShadersOverride(bool enabled) : previous(ExchangeThreadGcnGuestShadersOverride(enabled)) {}
    ~ScopedGcnGuestShadersOverride() { ExchangeThreadGcnGuestShadersOverride(previous); }
    ScopedGcnGuestShadersOverride(const ScopedGcnGuestShadersOverride&) = delete;
    ScopedGcnGuestShadersOverride& operator=(const ScopedGcnGuestShadersOverride&) = delete;

private:
    std::optional<bool> previous;
};
RdnaProgram DecodeRdnaFrontProgram(std::span<const std::uint32_t> front);
void DecodeRdnaProgram(std::span<const std::uint32_t> code, RdnaProgram& program);
RdnaOperand DecodeRdnaScalarSource(std::uint32_t code, std::uint32_t programCounter);
RdnaOperand DecodeRdnaScalarDestination(std::uint32_t code, std::uint32_t programCounter);
RdnaOperand DecodeRdnaVectorGpr(std::uint32_t reg);
std::uint64_t RdnaApertureSourceValue(const RdnaOperand& operand);
void ReadRdnaLiteralOperands(std::span<const std::uint32_t> code, std::uint32_t wordIndex, RdnaInstruction& instruction);
void SetRdnaRawWords(RdnaInstruction& instruction, std::span<const std::uint32_t> code, std::uint32_t wordIndex, std::uint32_t wordCount);
void SetRdnaUnsupported(RdnaInstruction& instruction, RdnaInstructionFamily family, std::uint32_t opcodeId, const char* reason);
std::string RdnaOperandToString(const RdnaOperand& operand);
const char* RdnaImageDimensionToString(RdnaImageDimension dimension);
std::string RdnaInstructionToString(const RdnaInstruction& instruction);
std::string RdnaProgramToString(const RdnaProgram& program);

}

#endif
