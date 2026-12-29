#include "ControlFlow/RequestFields.hpp"

namespace ShaderRecompiler {

extern const RequestField Field28376LinkedTableLiterals{
    [](const RecompileRequest& request) { return !request.context.linkedTableLiterals.empty(); },
    [](RequestWriter& writer, const RecompileRequest& request) { writer.WriteU32Span(request.context.linkedTableLiterals); },
    [](RequestReader& reader, DeserializedRequest& result) {
        result.linkedTableLiterals = reader.ReadU32Vector();
        result.request.context.linkedTableLiterals = result.linkedTableLiterals;
    }};

}
