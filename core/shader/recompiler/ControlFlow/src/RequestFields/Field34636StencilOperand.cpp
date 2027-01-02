#include <stdexcept>
#include "ControlFlow/RequestFields.hpp"

namespace ShaderRecompiler {

extern const RequestField Field34636StencilOperand{
    [](const RecompileRequest& request) { return request.context.pixel.has_value() && request.context.pixel->stencilOperationValueCombines; },
    [](RequestWriter& writer, const RecompileRequest& request) { writer.WriteBool(request.context.pixel->stencilOperationValueCombines); },
    [](RequestReader& reader, DeserializedRequest& result) {
        if (!result.request.context.pixel.has_value()) throw std::runtime_error("RequestSerializer: an exported stencil operand without a pixel stage");
        const auto combines = reader.ReadBool();
        result.request.context.pixel->stencilOperationValueCombines = combines;
        result.pixel = *result.request.context.pixel;
    }};

}
