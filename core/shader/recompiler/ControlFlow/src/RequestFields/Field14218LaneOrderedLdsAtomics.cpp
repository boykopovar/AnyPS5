#include "ControlFlow/RequestFields.hpp"

namespace ShaderRecompiler {

extern const RequestField Field14218LaneOrderedLdsAtomics{
    [](const RecompileRequest& request) { return request.target.laneOrderedLdsAtomics; },
    [](RequestWriter& writer, const RecompileRequest& request) { writer.WriteBool(request.target.laneOrderedLdsAtomics); },
    [](RequestReader& reader, DeserializedRequest& result) { result.request.target.laneOrderedLdsAtomics = reader.ReadBool(); }};

}
