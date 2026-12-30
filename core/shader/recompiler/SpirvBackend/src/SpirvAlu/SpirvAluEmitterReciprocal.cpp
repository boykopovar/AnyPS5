#include "SpirvBackend/SpirvEmitterHelpers.hpp"
#include "SpirvBackend/SpirvEmitterInstructions.hpp"
#include <spirv/unified1/spirv.hpp>
#include <cstdint>
#include <cstdlib>

namespace ShaderRecompiler {
namespace {

std::uint32_t Reciprocal(SpirvEmitterState& state, std::uint32_t value) {
    const auto device = Binary(state, spv::OpFDiv, TypeF32(state), ConstantF32(state, 0x3f800000u), value);
    return ExactReciprocal() ? HardwareReciprocal32(state, value, device) : device;
}

}

bool ExactReciprocal() {
    static const bool exact = std::getenv("APS5_EXACT_RCP") != nullptr;
    return exact;
}

std::uint32_t EmitFPRecip32(SpirvEmitterState& state, std::uint32_t arg0) {
    return Reciprocal(state, arg0);
}

std::uint32_t EmitFPRecipIFlag32(SpirvEmitterState& state, std::uint32_t arg0) {
    return Reciprocal(state, arg0);
}

}
