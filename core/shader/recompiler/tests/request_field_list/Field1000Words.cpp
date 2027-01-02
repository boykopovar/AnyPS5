#include "ControlFlow/RequestFields.hpp"
#include "tests/RequestFieldListValues.hpp"

namespace ShaderRecompiler {

extern const RequestField Field1000Words{
    [](const RecompileRequest&) { return RequestFieldListTests::words.has_value(); },
    [](RequestWriter& writer, const RecompileRequest&) { writer.WriteU32Span(*RequestFieldListTests::words); },
    [](RequestReader& reader, DeserializedRequest&) { RequestFieldListTests::words = reader.ReadU32Vector(); }};

}
