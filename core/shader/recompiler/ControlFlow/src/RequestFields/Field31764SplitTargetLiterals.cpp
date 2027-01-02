#include "ControlFlow/RequestFields.hpp"

namespace ShaderRecompiler {

extern const RequestField Field31764SplitTargetLiterals{
    [](const RecompileRequest& request) { return !request.context.splitTargetLiterals.empty(); },
    [](RequestWriter& writer, const RecompileRequest& request) { writer.WriteU32Span(request.context.splitTargetLiterals); },
    [](RequestReader& reader, DeserializedRequest& result) {
        result.splitTargetLiterals = reader.ReadU32Vector();
        result.request.context.splitTargetLiterals = result.splitTargetLiterals;
    }};

}
