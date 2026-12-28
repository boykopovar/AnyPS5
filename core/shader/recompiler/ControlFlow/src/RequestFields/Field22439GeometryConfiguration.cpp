#include "ControlFlow/RequestFields.hpp"

namespace ShaderRecompiler {

extern const RequestField Field22439GeometryConfiguration{
    [](const RecompileRequest& request) { return request.graphics.has_value() && request.graphics->geometry.has_value(); },
    [](RequestWriter& writer, const RecompileRequest& request) {
        const auto& geometry = *request.graphics->geometry;
        for (const auto value : {geometry.inputVertices, geometry.outputTopology, geometry.maxVertices, geometry.instances, geometry.esgsItemDwords, geometry.vertexDwords}) writer.WriteU32(value);
        writer.WriteU64(geometry.exports.size());
        for (const auto& copy : geometry.exports) {
            writer.WriteU32(copy.target);
            writer.WriteU32(copy.enable);
            writer.WriteU32(copy.constants);
            for (const auto value : copy.values) writer.WriteU32(value);
            writer.WriteBool(copy.done);
        }
    },
    [](RequestReader& reader, DeserializedRequest& result) {
        if (!result.request.graphics.has_value()) throw std::runtime_error("RequestSerializer: a geometry configuration without a graphics context");
        GeometryConfiguration geometry;
        for (auto* value : {&geometry.inputVertices, &geometry.outputTopology, &geometry.maxVertices, &geometry.instances, &geometry.esgsItemDwords, &geometry.vertexDwords}) *value = reader.ReadU32();
        const auto count = reader.ReadU64();
        reader.Require(count, 29u);
        for (std::uint64_t i = 0; i < count; i++) {
            GeometryCopyExport copy;
            copy.target = reader.ReadU32();
            copy.enable = reader.ReadU32();
            copy.constants = reader.ReadU32();
            for (auto& value : copy.values) value = reader.ReadU32();
            copy.done = reader.ReadBool();
            geometry.exports.push_back(copy);
        }
        result.graphicsStorage->geometry = std::move(geometry);
        result.request.graphics->geometry = result.graphicsStorage->geometry;
    }};

}
