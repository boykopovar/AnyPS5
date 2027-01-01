#include <stdexcept>
#include "ControlFlow/RequestFields.hpp"

namespace ShaderRecompiler {

extern const RequestField Field32393PixelScratch{
    [](const RecompileRequest& request) { return request.context.pixel.has_value() && request.context.pixel->scratchOffsetSgpr != 0u; },
    [](RequestWriter& writer, const RecompileRequest& request) {
        writer.WriteU32(request.context.pixel->scratchOffsetSgpr);
        writer.WriteU32(request.context.pixel->scratchLaneDwords);
    },
    [](RequestReader& reader, DeserializedRequest& result) {
        if (!result.request.context.pixel.has_value()) throw std::runtime_error("RequestSerializer: pixel scratch without a pixel stage");
        result.request.context.pixel->scratchOffsetSgpr = reader.ReadU32();
        result.request.context.pixel->scratchLaneDwords = reader.ReadU32();
        if (result.request.context.pixel->scratchOffsetSgpr == 0u || result.request.context.pixel->scratchOffsetSgpr >= 104u) throw std::runtime_error("RequestSerializer: invalid pixel scratch offset register");
    }};

}
