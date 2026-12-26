#include "SpirvBackend/SpirvEmitterHelpers.hpp"
#include "SpirvBackend/SpirvEmitterInstructions.hpp"
#include <spirv/unified1/spirv.hpp>
#include <cstdint>
#include <cstdlib>

namespace ShaderRecompiler {
namespace {

std::uint32_t Reciprocal(SpirvEmitterState& state, std::uint32_t value) {
    const auto device = KeepNativeUnaryF32(state, NativeUnaryF32::Rcp, Binary(state, spv::OpFDiv, TypeF32(state), ConstantF32(state, 0x3f800000u), value));
    return ExactReciprocal() ? HardwareReciprocal32(state, value, device) : device;
}

}

std::uint32_t KeepNativeUnaryF32(SpirvEmitterState& state, std::uint32_t function, std::uint32_t result) {
    if ((state.nativeUnaryF32 & function) != 0u) state.module.AddAnnotation(spv::OpDecorate, result, spv::DecorationNoContraction);
    return result;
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
