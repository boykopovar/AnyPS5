#include "ControlFlow/RequestFields.hpp"
#include "PipelineSpecialization.hpp"
#include "tests/RequestFieldListValues.hpp"
#include <algorithm>
#include <source_location>
#include <stdexcept>
#include <string>
#include <string_view>

using namespace ShaderRecompiler;
using RequestFieldListTests::word;
using RequestFieldListTests::words;

namespace {

constexpr std::string_view Alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) throw std::runtime_error("request field list test failed at line " + std::to_string(location.line()));
}

std::string Decode(std::string_view text) {
    std::string bytes;
    std::uint32_t bits = 0u;
    std::uint32_t count = 0u;
    for (const char character : text) {
        if (character == '=') break;
        bits = bits << 6u | static_cast<std::uint32_t>(Alphabet.find(character));
        count += 6u;
        if (count < 8u) continue;
        count -= 8u;
        bytes.push_back(static_cast<char>(bits >> count & 0xffu));
    }
    return bytes;
}

std::string Encode(std::string_view bytes) {
    std::string text;
    for (std::size_t at = 0; at < bytes.size(); at += 3u) {
        const auto part = bytes.substr(at, 3u);
        std::uint32_t bits = 0u;
        for (std::size_t index = 0; index < 3u; ++index) bits = bits << 8u | (index < part.size() ? static_cast<std::uint8_t>(part[index]) : 0u);
        for (std::size_t index = 0; index < 4u; ++index) text.push_back(index <= part.size() ? Alphabet[bits >> (18u - 6u * index) & 63u] : '=');
    }
    return text;
}

std::string List(std::uint32_t count, std::initializer_list<std::pair<std::uint32_t, std::string>> entries) {
    std::string bytes;
    RequestWriter writer(bytes);
    writer.WriteU32(count);
    for (const auto& [id, payload] : entries) {
        writer.WriteU32(id);
        writer.WriteString(payload);
    }
    return bytes;
}

void RequireRefused(const std::string& bytes, std::string_view message, std::source_location location = std::source_location::current()) {
    std::string error;
    try {
        static_cast<void>(RequestSerializer{}.Deserialize(Encode(bytes)));
    } catch (const std::runtime_error& refused) {
        error = refused.what();
    }
    Require(error == message, location);
}

void VerifyTable() {
    const auto fields = RequestFields();
    Require(fields.size() == 2u && fields[0].id == 9u && fields[1].id == 1000u);
}

std::uint32_t Mode() {
    if (!PipelineSpecialization::RuntimeGraphicsFields(false)) return RuntimeGraphicsFieldsOff;
    return PipelineSpecialization::RuntimeGraphicsFormats(false) ? RuntimeGraphicsFieldsAll : RuntimeGraphicsFieldsStride;
}

void VerifyRoundTrips() {
    const RequestSerializer serializer;
    const std::vector<std::uint32_t> values{3u, 0u, 0xffffffffu};
    for (std::uint32_t mask = 0u; mask < 512u; ++mask) {
        RecompileRequest request{};
        request.target.splitWaveGroups = true;
        request.target.sharedInt64Atomics = (mask & 1u) != 0u;
        request.target.bindlessImages = (mask & 2u) != 0u;
        if ((mask & 4u) != 0u) request.gcnGuestShaders = (mask & 1u) == 0u;
        if ((mask & 8u) != 0u) request.target.descriptorLimits = DescriptorTargetLimits{1u << 20u, 1u << 19u};
        if ((mask & 16u) != 0u) {
            request.graphics.emplace();
            request.graphics->emulateBarycentrics = true;
            request.graphics->specializedImageSelectors = (mask & 256u) != 0u;
        }
        const bool graphicsState = Mode() != RuntimeGraphicsFieldsOff || (request.graphics.has_value() && request.graphics->specializedImageSelectors);
        const std::vector<std::uint32_t> splitState{3u, 7u, 11u, 13u, 17u};
        const std::vector<std::uint32_t> liftedOffsets{0x1e8cu, 0x1ea4u};
        if ((mask & 32u) != 0u) request.context.splitState = splitState;
        if ((mask & 64u) != 0u) request.context.liftedOffsets = liftedOffsets;
        request.target.coupledF16F64Denorms = (mask & 128u) != 0u;
        word.reset();
        words.reset();
        const auto plain = serializer.Serialize(request);
        Require(RequestSerializer::Version(plain) != FieldListRequestVersion);
        const auto unlisted = serializer.Deserialize(plain);
        Require(serializer.Serialize(unlisted.request) == plain);
        Require((RequestSerializer::Version(plain) == GraphicsFieldsRequestVersion) == graphicsState);
        for (const auto [hasWord, hasWords] : {std::pair{true, false}, std::pair{false, true}, std::pair{true, true}}) {
            word.reset();
            words.reset();
            if (hasWord) word = 0x12345678u;
            if (hasWords) words = values;
            const auto encoded = serializer.Serialize(request);
            Require(RequestSerializer::Version(encoded) == 106u);
            if (!graphicsState && !request.context.liftedOffsets.empty()) {
                std::string list;
                RequestWriter writer(list);
                writer.WriteBool(false);
                writer.WriteU32((hasWord ? 1u : 0u) + (hasWords ? 1u : 0u));
                if (hasWord) {
                    writer.WriteU32(9u);
                    writer.WriteString(std::string("\x78\x56\x34\x12", 4u));
                }
                if (hasWords) {
                    std::string payload;
                    RequestWriter(payload).WriteU32Span(values);
                    writer.WriteU32(1000u);
                    writer.WriteString(payload);
                }
                auto expected = Decode(plain);
                Require(RequestSerializer::Version(plain) == LiftedOffsetsRequestVersion && expected[4] == 112);
                expected[4] = 106;
                expected.insert(expected.size() - (request.graphics.has_value() ? 1u : 0u), list);
                Require(Decode(encoded) == expected);
            }
            word.reset();
            words.reset();
            const auto replay = serializer.Deserialize(encoded);
            Require(word == (hasWord ? std::optional{0x12345678u} : std::nullopt) && words == (hasWords ? std::optional{values} : std::nullopt));
            Require(replay.request.target.splitWaveGroups && replay.request.target.sharedInt64Atomics == request.target.sharedInt64Atomics && replay.request.target.bindlessImages == request.target.bindlessImages);
            Require(std::ranges::equal(replay.request.context.splitState, request.context.splitState) && std::ranges::equal(replay.request.context.liftedOffsets, request.context.liftedOffsets));
            Require(replay.request.target.coupledF16F64Denorms == request.target.coupledF16F64Denorms);
            Require(replay.request.gcnGuestShaders == request.gcnGuestShaders);
            Require(replay.request.target.descriptorLimits == (graphicsState || PipelineSpecialization::RuntimeDescriptorFields(true) ? request.target.descriptorLimits : std::nullopt) && replay.request.target.descriptorLimits == unlisted.request.target.descriptorLimits);
            Require(replay.runtimeGraphicsFields == unlisted.runtimeGraphicsFields && replay.runtimeDescriptorFields == unlisted.runtimeDescriptorFields);
            Require(!graphicsState || (replay.runtimeGraphicsFields == Mode() && replay.runtimeDescriptorFields == PipelineSpecialization::RuntimeDescriptorFields(true)));
            Require(replay.request.graphics.has_value() == request.graphics.has_value() && (!request.graphics || (replay.request.graphics->emulateBarycentrics && replay.request.graphics->specializedImageSelectors == request.graphics->specializedImageSelectors)));
            Require(serializer.Serialize(replay.request) == encoded);
        }
    }
    word.reset();
    words.reset();
}

void VerifyRefusals() {
    const std::string wordBytes("\x78\x56\x34\x12", 4u);
    const std::string noWords(8u, '\0');
    word = 0x12345678u;
    words.emplace();
    auto body = Decode(RequestSerializer{}.Serialize({}));
    const auto good = List(2u, {{9u, wordBytes}, {1000u, noWords}});
    Require(body.ends_with(good));
    body.resize(body.size() - good.size());
    static_cast<void>(RequestSerializer{}.Deserialize(Encode(body + good)));
    RequireRefused(body + List(0u, {}), "RequestSerializer: a written field list is empty");
    RequireRefused(body + List(1u, {{10u, wordBytes}}), "RequestSerializer: unknown request field 10");
    RequireRefused(body + List(2u, {{9u, wordBytes}, {1001u, noWords}}), "RequestSerializer: unknown request field 1001");
    RequireRefused(body + List(2u, {{9u, wordBytes}, {9u, wordBytes}}), "RequestSerializer: request field 9 is repeated or out of order");
    RequireRefused(body + List(2u, {{1000u, noWords}, {9u, wordBytes}}), "RequestSerializer: request field 9 is repeated or out of order");
    RequireRefused(body + List(1u, {{0u, wordBytes}}), "RequestSerializer: request field 0 is repeated or out of order");
    RequireRefused(body + List(1u, {{9u, wordBytes + '\0'}}), "RequestSerializer: request field 9 has unread data");
    RequireRefused(body + List(1u, {{9u, wordBytes.substr(1u)}}), "RequestSerializer: truncated data");
    RequireRefused(body + List(2u, {{9u, wordBytes}}), "RequestSerializer: truncated data");
    for (std::size_t missing = 1u; missing <= good.size(); ++missing) RequireRefused(body + good.substr(0u, good.size() - missing), "RequestSerializer: truncated data");
    auto longer = List(1u, {{9u, wordBytes}});
    longer[8] = 5;
    RequireRefused(body + longer, "RequestSerializer: truncated data");
    RequireRefused(body + List(1u, {{9u, wordBytes}, {1000u, noWords}}), "RequestSerializer: emulated barycentrics without a graphics context");
    if (Mode() != RuntimeGraphicsFieldsOff) return;
    Require(body.back() == '\0');
    body.pop_back();
    RequireRefused(body + std::string("\1\3\0\0\0\0\0", 7u) + good, "RequestSerializer: invalid run-time graphics fields mode");
    RequireRefused(body + std::string("\1\0\0\0\0\0\1", 7u) + good, "RequestSerializer: specialized image selectors without a graphics context");
    const auto replay = RequestSerializer{}.Deserialize(Encode(body + std::string("\1\2\0\0\0\1\0", 7u) + good));
    Require(replay.runtimeGraphicsFields == RuntimeGraphicsFieldsStride && replay.runtimeDescriptorFields == true && word == 0x12345678u);
}

}

int main() {
    VerifyTable();
    VerifyRoundTrips();
    VerifyRefusals();
}
