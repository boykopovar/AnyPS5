#include "ControlFlow/RequestFields.hpp"

namespace ShaderRecompiler {

extern const RequestField Field14217CoherentBufferAtomics{
    [](const RecompileRequest& request) { return request.target.coherentBufferAtomics; },
    [](RequestWriter& writer, const RecompileRequest& request) { writer.WriteBool(request.target.coherentBufferAtomics); },
    [](RequestReader& reader, DeserializedRequest& result) { result.request.target.coherentBufferAtomics = reader.ReadBool(); }};

}
