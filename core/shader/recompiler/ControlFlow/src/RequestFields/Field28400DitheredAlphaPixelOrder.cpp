#include "ControlFlow/RequestFields.hpp"

namespace ShaderRecompiler {

namespace {

constexpr std::uint8_t DefaultPixelOrder = 0xe4u;

bool roundedAlphaToCoverage(const ShaderPixelStageInfo& pixel) {
    return pixel.ditheredAlphaToCoverage && pixel.ditheredAlphaSamples != 2u && pixel.singleSampleDither != SingleSampleDither::E701;
}

}

extern const RequestField Field28400DitheredAlphaPixelOrder{
    [](const RecompileRequest& request) { return request.context.pixel.has_value() && request.context.pixel->ditheredAlphaPixelOrder != DefaultPixelOrder; },
    [](RequestWriter& writer, const RecompileRequest& request) {
        if (!roundedAlphaToCoverage(*request.context.pixel)) throw std::runtime_error("RequestSerializer: a dithered alpha pixel order without rounded alpha-to-coverage");
        writer.WriteU8(request.context.pixel->ditheredAlphaPixelOrder);
    },
    [](RequestReader& reader, DeserializedRequest& result) {
        const auto order = reader.ReadU8();
        auto& pixel = result.request.context.pixel;
        if (order == DefaultPixelOrder || !pixel.has_value() || !roundedAlphaToCoverage(*pixel)) throw std::runtime_error("RequestSerializer: invalid dithered alpha pixel order");
        pixel->ditheredAlphaPixelOrder = order;
    }};

}
