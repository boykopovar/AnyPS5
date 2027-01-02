#include <stdexcept>
#include "ControlFlow/RequestFields.hpp"

namespace ShaderRecompiler {

extern const RequestField Field35072TargetNanPayloadMask{
    [](const RecompileRequest& request) { return request.context.pixel.has_value() && request.context.pixel->targetNanPayloadMask != 0xffu; },
    [](RequestWriter& writer, const RecompileRequest& request) { writer.WriteU8(request.context.pixel->targetNanPayloadMask); },
    [](RequestReader& reader, DeserializedRequest& result) {
        if (!result.request.context.pixel.has_value()) throw std::runtime_error("RequestSerializer: target NaN payload mask without a pixel stage");
        result.request.context.pixel->targetNanPayloadMask = reader.ReadU8();
    }};

}
