#include "ControlFlow/RequestFields.hpp"

namespace ShaderRecompiler {

extern const RequestField Field27847TargetOptions{
    [](const RecompileRequest& request) { return request.target.pixelWave32Subgroups || request.target.spannedShuffleThroughMemory; },
    [](RequestWriter& writer, const RecompileRequest& request) {
        writer.WriteBool(request.target.pixelWave32Subgroups);
        writer.WriteBool(request.target.spannedShuffleThroughMemory);
    },
    [](RequestReader& reader, DeserializedRequest& result) {
        result.request.target.pixelWave32Subgroups = reader.ReadBool();
        result.request.target.spannedShuffleThroughMemory = reader.ReadBool();
    }};

}
