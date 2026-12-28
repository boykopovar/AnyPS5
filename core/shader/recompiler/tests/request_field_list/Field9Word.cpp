#include "ControlFlow/RequestFields.hpp"
#include "tests/RequestFieldListValues.hpp"

namespace ShaderRecompiler {

extern const RequestField Field9Word{
    [](const RecompileRequest&) { return RequestFieldListTests::word.has_value(); },
    [](RequestWriter& writer, const RecompileRequest&) { writer.WriteU32(*RequestFieldListTests::word); },
    [](RequestReader& reader, DeserializedRequest&) { RequestFieldListTests::word = reader.ReadU32(); }};

}
