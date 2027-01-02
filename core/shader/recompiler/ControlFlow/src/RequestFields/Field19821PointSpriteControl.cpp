#include "ControlFlow/RequestFields.hpp"

namespace ShaderRecompiler {

extern const RequestField Field19821PointSpriteControl{
    [](const RecompileRequest& request) { return request.context.pixel.has_value() && request.context.pixel->pointSpriteControl != 0u; },
    [](RequestWriter& writer, const RecompileRequest& request) { writer.WriteU32(request.context.pixel->pointSpriteControl); },
    [](RequestReader& reader, DeserializedRequest& result) {
        if (!result.request.context.pixel.has_value()) throw std::runtime_error("RequestSerializer: point sprite control without pixel info");
        result.request.context.pixel->pointSpriteControl = reader.ReadU32();
        result.pixel = *result.request.context.pixel;
    }};

}
