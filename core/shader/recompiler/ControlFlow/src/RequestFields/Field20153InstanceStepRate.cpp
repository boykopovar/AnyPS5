#include "ControlFlow/RequestFields.hpp"

namespace ShaderRecompiler {

extern const RequestField Field20153InstanceStepRate{
    [](const RecompileRequest& request) { return request.context.vertex.has_value() && request.context.vertex->instanceStepRate != 1u; },
    [](RequestWriter& writer, const RecompileRequest& request) { writer.WriteU32(request.context.vertex->instanceStepRate); },
    [](RequestReader& reader, DeserializedRequest& result) {
        if (!result.request.context.vertex.has_value()) throw std::runtime_error("RequestSerializer: an instance step rate without a vertex stage");
        const auto rate = reader.ReadU32();
        result.request.context.vertex->instanceStepRate = rate;
        result.vertex = *result.request.context.vertex;
    }};

}
