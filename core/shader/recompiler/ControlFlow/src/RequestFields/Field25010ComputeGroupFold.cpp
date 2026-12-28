#include "ControlFlow/RequestFields.hpp"

namespace ShaderRecompiler {

extern const RequestField Field25010ComputeGroupFold{
    [](const RecompileRequest& request) { return request.context.compute.has_value() && request.context.compute->groupFold; },
    [](RequestWriter&, const RecompileRequest&) {},
    [](RequestReader&, DeserializedRequest& result) {
        if (!result.request.context.compute.has_value()) throw std::runtime_error("RequestSerializer: a group fold without a compute stage");
        result.request.context.compute->groupFold = true;
    }};

}
