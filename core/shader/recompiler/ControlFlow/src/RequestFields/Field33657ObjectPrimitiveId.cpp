#include "ControlFlow/RequestFields.hpp"

namespace ShaderRecompiler {

extern const RequestField Field33657ObjectPrimitiveId{
    [](const RecompileRequest& request) { return request.context.pixel.has_value() && request.context.pixel->objectPrimitiveId; },
    [](RequestWriter& writer, const RecompileRequest& request) {
        writer.WriteU32(request.context.pixel->objectPrimitiveIdOutput);
        writer.WriteU32(request.context.pixel->writtenColorExports);
    },
    [](RequestReader& reader, DeserializedRequest& result) {
        if (!result.request.context.pixel.has_value()) throw std::runtime_error("RequestSerializer: object and primitive ID output requires a pixel stage");
        const auto output = reader.ReadU32();
        const auto written = reader.ReadU32();
        auto& pixel = *result.request.context.pixel;
        pixel.objectPrimitiveId = true;
        pixel.objectPrimitiveIdOutput = output;
        pixel.writtenColorExports = written;
        result.pixel = pixel;
    }};

}
