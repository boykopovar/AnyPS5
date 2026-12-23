#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "Recompiler.hpp"
#include "Optimization/RequestMemoryView.hpp"
#include "Optimization/ResourceProgram.hpp"
#include "VulkanTestDevice.hpp"
#include "ExecutionHelpers.hpp"
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Lanes = 32;
constexpr std::uint32_t InputBytes = Lanes * 4u;
constexpr std::uint32_t Fill = 0xdeadbeefu;
constexpr std::uint32_t Format32UInt = 20;
constexpr std::uint32_t Format16UInt = 11;
constexpr std::uint32_t Format32Float = 22;
alignas(256) std::array<std::uint32_t, Lanes> Input{};
alignas(256) std::array<std::uint32_t, Lanes * 4u> Output{};

constexpr std::array<std::uint32_t, 16> LoadCode(std::uint32_t marker) {
    return {0x34020082u, 0xe0001000u, 0x80000201u, 0xe0301000u, 0x80000301u, 0xbf8c0000u,
            0xe0101000u, 0x80000201u, 0xe0701000u, 0x80000301u,
            0xe0701000u, 0x80010201u, 0xe0701080u + marker * 4u, 0x80010301u, 0xbf800000u | marker, 0xbf810000u};
}

constexpr std::array<std::uint32_t, 14> VectorCode(std::uint32_t marker) {
    return {0x34020084u, 0xe00c1000u, 0x80000201u, 0xbf8c0000u,
            0xe0701000u, 0x80010201u, 0xe0701004u, 0x80010301u, 0xe0701008u, 0x80010401u, 0xe070100cu, 0x80010501u,
            0xbf800000u | marker, 0xbf810000u};
}

constexpr std::array<std::uint32_t, 9> AtomicCode(std::uint32_t marker) {
    return {0x34020082u, 0x7e040285u, 0xe0c85000u, 0x80000201u, 0xbf8c0000u, 0xe0701000u, 0x80010201u, 0xbf800000u | marker, 0xbf810000u};
}

constexpr std::array<std::uint32_t, 9> AtomicOrCode(std::uint32_t marker) {
    return {0x34020082u, 0x7e040285u, 0xe0e85000u, 0x80000201u, 0xbf8c0000u, 0xe0701000u, 0x80010201u, 0xbf800000u | marker, 0xbf810000u};
}

constexpr std::array<std::uint32_t, 8> RawCode(std::uint32_t marker) {
    return {0x34020082u, 0xe0302000u, 0x80000200u, 0xbf8c0000u, 0xe0701000u, 0x80010201u, 0xbf800000u | marker, 0xbf810000u};
}

constexpr std::array<std::uint32_t, 8> TypedLoadCode(std::uint32_t marker) {
    return {0x34020082u, 0xe8a01000u, 0x80000201u, 0xbf8c0000u, 0xe0701000u, 0x80010201u, 0xbf800000u | marker, 0xbf810000u};
}

constexpr std::array<std::uint32_t, 5> TypedStoreCode(std::uint32_t marker) {
    return {0x34020082u, 0xe8a41000u, 0x80000101u, 0xbf800000u | marker, 0xbf810000u};
}

constexpr std::uint32_t RawStride = 16u;
alignas(256) std::array<std::uint32_t, Lanes * RawStride / 4u> RawInput{};
alignas(256) std::array<std::uint32_t, Lanes * 4u> VectorInput{};

enum class Mode { Direct, Captured, Prepared };

alignas(256) constexpr std::array Codes{LoadCode(0u), LoadCode(1u), LoadCode(2u), LoadCode(3u), LoadCode(4u), LoadCode(5u)};
alignas(256) constexpr std::array VectorCodes{VectorCode(8u), VectorCode(9u), VectorCode(10u)};
alignas(256) constexpr std::array AtomicCodes{AtomicCode(12u), AtomicCode(13u), AtomicCode(14u)};
alignas(256) constexpr std::array RawCodes{RawCode(16u), RawCode(17u), RawCode(18u)};
alignas(256) constexpr std::array AtomicOrCodes{AtomicOrCode(20u), AtomicOrCode(21u), AtomicOrCode(22u)};
alignas(256) constexpr std::array FormattedVectorCodes{VectorCode(20u), VectorCode(21u), VectorCode(22u)};
alignas(256) constexpr std::array TypedLoadCodes{TypedLoadCode(24u), TypedLoadCode(25u), TypedLoadCode(26u)};
alignas(256) constexpr std::array TypedStoreCodes{TypedStoreCode(28u), TypedStoreCode(29u), TypedStoreCode(30u)};

std::array<std::uint32_t, 4> Descriptor(const void* data, std::uint32_t records, std::uint32_t format, std::uint32_t stride = 0u) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    const auto oobSelect = stride != 0u ? 0u : 3u;
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu) | (stride << 16u), records, (0x01016facu & ~(0x7fu << 12u)) | (format << 12u) | (oobSelect << 28u)};
}

constexpr std::array<std::uint32_t, 4> GameNull{0x00000000u, 0x00080050u, 0x00000000u, 0x00005204u};
constexpr std::array<std::uint32_t, 4> GameNullTwin{0x00000000u, 0x00100000u, 0x00000000u, (Format32UInt << 12u) | (1u << 9u) | 5u};
constexpr std::array<std::uint32_t, 4> FloatNull{0x00000000u, 0x00080050u, 0x00000000u, (Format32Float << 12u) | (1u << 9u) | 4u};
constexpr std::array<std::uint32_t, 4> ZeroNull{0u, 0u, 0u, 0u};

bool RuntimeRawField(const char* group) {
    return std::getenv("APS5_NO_RUNTIME_BUFFER_WORDS") == nullptr && std::getenv(group) == nullptr;
}

struct RuntimeFields {
    bool word1;
    bool word3;
    bool alignment;
};

RuntimeFields FormattedReadOnlyFields() {
    return {RuntimeRawField("APS5_NO_RUNTIME_BUFFER_STRIDE"), RuntimeRawField("APS5_NO_RUNTIME_BUFFER_FORMAT") && std::getenv("APS5_NO_RUNTIME_FORMATTED_BUFFER_FORMAT") == nullptr, RuntimeRawField("APS5_NO_RUNTIME_BUFFER_ALIGNMENT")};
}

RuntimeFields FormattedWrittenFields() {
    const bool word3 = RuntimeRawField("APS5_NO_RUNTIME_BUFFER_FORMAT") && std::getenv("APS5_NO_RUNTIME_FORMATTED_BUFFER_FORMAT") == nullptr && std::getenv("APS5_RUNTIME_WRITTEN_FORMATTED_BUFFER_FORMAT") != nullptr;
    return {RuntimeRawField("APS5_NO_RUNTIME_BUFFER_STRIDE"), word3, RuntimeRawField("APS5_NO_RUNTIME_BUFFER_ALIGNMENT") && std::getenv("APS5_RUNTIME_WRITTEN_BUFFER_ALIGNMENT") != nullptr};
}

bool SameKeyedFields(const std::array<std::uint32_t, 4>& left, const std::array<std::uint32_t, 4>& right, const RuntimeFields& runtime) {
    const auto fields = [](const std::array<std::uint32_t, 4>& words) {
        const auto stride = (words[1] >> 16u) & 0x3fffu;
        const auto tail = (stride == 0u ? words[2] : stride * words[2]) & 3u;
        return std::array<std::uint32_t, 4>{words[1] & 0xffff0000u, words[3], words[0] & 3u, tail != 0u ? 1u : 0u};
    };
    const auto a = fields(left);
    const auto b = fields(right);
    return (runtime.word1 || a[0] == b[0]) && (runtime.word3 || a[1] == b[1]) && (runtime.alignment || (a[2] == b[2] && a[3] == b[3]));
}

std::string KeyedFieldsName(bool shared) {
    return shared ? "the same keyed fields in every V# field it specializes" : "keyed fields that differ in a V# field it specializes";
}

std::uint32_t Pattern(std::uint32_t lane) {
    return 0x9e3779b9u * (lane + 1u) ^ 0x01234567u;
}

struct Outcome {
    std::uint64_t pipeline = 0;
    std::vector<std::uint32_t> spirv;
};

Outcome Dispatch(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> code, const std::array<std::uint32_t, 4>& optional, const std::string& name, Mode mode) {
    for (std::uint32_t lane = 0; lane < Lanes; ++lane) Input[lane] = Pattern(lane);
    Output.fill(Fill);
    std::vector<std::uint32_t> userData(optional.begin(), optional.end());
    const auto output = Descriptor(Output.data(), sizeof(Output), Format32UInt);
    userData.insert(userData.end(), output.begin(), output.end());
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Lanes, 1, 1}, 0u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {Lanes, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = true;
    const auto result = [&] {
        if (mode == Mode::Direct) return ShaderRecompiler::Recompile(request);
        ShaderRecompiler::RequestMemoryView memoryView(request.context.memory);
        const auto runtime = memoryView.MakeRuntime(request.context.userData, request.shader.codeAddress);
        if (mode == Mode::Captured) return *ShaderRecompiler::Recompile(request, *ShaderRecompiler::CaptureResources(request, runtime));
        const auto handle = ShaderRecompiler::PrepareShader(request);
        const auto invocation = ShaderRecompiler::PreparedShaderInvocation::TryCreate(request, handle);
        Require(invocation.has_value(), "the prepared shader refused its own request");
        return *invocation->Materialize(*invocation->Capture(runtime));
    }();
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device.WaitIdle();
    Outcome outcome;
    outcome.pipeline = result.PipelineVariantId();
    outcome.spirv = result.spirv.Copy();
    Require(outcome.pipeline != 0u && !outcome.spirv.empty(), name + ": no specialized module");
    return outcome;
}

Outcome Run(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> code, std::uint32_t marker, const std::array<std::uint32_t, 4>& optional, const std::string& name, std::uint32_t mask, Mode mode) {
    auto outcome = Dispatch(device, code, optional, name, mode);
    const bool present = optional[2] != 0u && (optional[0] != 0u || (optional[1] & 0xffffu) != 0u);
    for (std::uint32_t lane = 0; lane < Lanes; ++lane) {
        Require(Input[lane] == Pattern(lane), name + ": an absent store changed its backing memory");
        const auto formatted = present ? Input[lane] & mask : 0u;
        const auto raw = present ? Input[lane] : 0u;
        Require(Output[lane] == formatted, name + ": lane " + std::to_string(lane) + " buffer_load_format_x is " + Hex(Output[lane]) + ", expected " + Hex(formatted));
        Require(Output[Lanes + marker + lane] == raw, name + ": lane " + std::to_string(lane) + " buffer_load_dword is " + Hex(Output[Lanes + marker + lane]) + ", expected " + Hex(raw));
    }
    return outcome;
}

void BoundThenNull(AgcDriver::VulkanDevice& device, Mode mode) {
    const auto marker = static_cast<std::uint32_t>(mode) * 2u;
    const auto& code = Codes[marker];
    const auto bound = Run(device, code, marker, Descriptor(Input.data(), InputBytes, Format32UInt), "bound", 0xffffffffu, mode);
    const auto absent = Run(device, code, marker, GameNull, "null V#", 0xffffffffu, mode);
    const auto runtime = FormattedWrittenFields();
    for (const auto& [descriptor, name] : {std::pair{GameNullTwin, std::string("null V# with other words")}, std::pair{FloatNull, std::string("32_FLOAT null V#")}, std::pair{ZeroNull, std::string("zero V#")}, std::pair{Descriptor(Input.data(), 0u, Format16UInt, InputBytes), std::string("zero records with backing memory")}}) {
        const auto other = Run(device, code, marker, descriptor, name, 0xffffffffu, mode);
        const bool shared = SameKeyedFields(descriptor, GameNull, runtime);
        Require((other.pipeline == absent.pipeline && other.spirv == absent.spirv) == shared, name + (shared ? " did not specialize as" : " specialized as") + " the first null V#, with " + KeyedFieldsName(shared));
    }
    const auto boundFields = Run(device, code, marker, Descriptor(nullptr, InputBytes, Format32UInt), "zero address with records", 0xffffffffu, mode);
    Require(boundFields.pipeline == bound.pipeline && boundFields.spirv == bound.spirv, "a null V# with the bound V#'s fields did not specialize as the bound V#");
    const auto again = Run(device, code, marker, Descriptor(Input.data(), InputBytes, Format32UInt), "bound again", 0xffffffffu, mode);
    Require(again.pipeline == bound.pipeline, "the bound slot changed modules after a null V#");
    const auto reformatted = Run(device, code, marker, Descriptor(Input.data(), 1u, Format16UInt, InputBytes), "bound 16_UINT structured stride 128", 0xffffu, mode);
    const bool shared = std::getenv("APS5_NO_RUNTIME_BUFFER_WORDS") == nullptr && std::getenv("APS5_NO_RUNTIME_BUFFER_FORMAT") == nullptr && std::getenv("APS5_NO_RUNTIME_BUFFER_STRIDE") == nullptr && std::getenv("APS5_NO_RUNTIME_FORMATTED_BUFFER_FORMAT") == nullptr && std::getenv("APS5_RUNTIME_WRITTEN_FORMATTED_BUFFER_FORMAT") != nullptr;
    if (shared) Require(reformatted.pipeline == bound.pipeline && reformatted.spirv == bound.spirv, "a bound slot with another format and stride got another module although the written slot's dword 1 and dword 3 are read at run time");
    else Require(reformatted.pipeline != bound.pipeline && reformatted.spirv != bound.spirv, "a bound slot with another format and stride shared the first bound slot's module");
    const auto absentAfter = Run(device, code, marker, GameNull, "null V# after another format", 0xffffffffu, mode);
    Require(absentAfter.pipeline == absent.pipeline && absentAfter.spirv == absent.spirv, "a null V# changed modules after the slot was bound with another format");
}

void NullThenBound(AgcDriver::VulkanDevice& device, Mode mode) {
    const auto marker = static_cast<std::uint32_t>(mode) * 2u + 1u;
    const auto& code = Codes[marker];
    const auto first = Run(device, code, marker, GameNull, "null V# before any bound slot", 0xffffffffu, mode);
    static_cast<void>(Run(device, code, marker, Descriptor(Input.data(), InputBytes, Format32UInt), "bound after null", 0xffffffffu, mode));
    const auto repeated = Run(device, code, marker, GameNull, "same null V# after the slot was bound", 0xffffffffu, mode);
    Require(repeated.pipeline == first.pipeline && repeated.spirv == first.spirv, "a null V# changed modules after a dispatch bound the slot");
    const auto zero = Run(device, code, marker, ZeroNull, "zero V# after the slot was bound", 0xffffffffu, mode);
    const bool shared = SameKeyedFields(ZeroNull, GameNull, FormattedWrittenFields());
    Require((zero.pipeline == first.pipeline && zero.spirv == first.spirv) == shared, std::string("a zero V# ") + (shared ? "did not specialize as" : "specialized as") + " the first null V#, with " + KeyedFieldsName(shared));
}

void NullFormattedVector(AgcDriver::VulkanDevice& device, Mode mode) {
    const auto& code = VectorCodes[static_cast<std::size_t>(mode)];
    std::vector<Outcome> outcomes;
    const auto expect = [&](const std::array<std::uint32_t, 4>& descriptor, const std::string& name, const std::array<std::uint32_t, 4>& expected) {
        outcomes.push_back(Dispatch(device, code, descriptor, name, mode));
        for (std::uint32_t lane = 0; lane < Lanes; ++lane) {
            Require(Input[lane] == Pattern(lane), name + ": a load changed its backing memory");
            for (std::uint32_t component = 0; component < 4u; ++component) {
                const auto value = Output[lane * 4u + component];
                Require(value == expected[component], name + ": lane " + std::to_string(lane) + " buffer_load_format_xyzw component " + std::to_string(component) + " is " + Hex(value) + ", expected " + Hex(expected[component]));
            }
        }
    };
    const std::array<std::array<std::uint32_t, 4>, 3> others{GameNullTwin, FloatNull, ZeroNull};
    expect(GameNull, "8_UINT null V# with DST_SEL X,0,0,1", {0u, 0u, 0u, 0u});
    expect(GameNullTwin, "32_UINT null V# with DST_SEL Y,0,0,1", {0u, 0u, 0u, 0u});
    expect(FloatNull, "32_FLOAT null V# with DST_SEL X,0,0,1", {0u, 0u, 0u, 0u});
    expect(ZeroNull, "zero V#", {0u, 0u, 0u, 0u});
    expect(GameNull, "8_UINT null V# with DST_SEL X,0,0,1 again", {0u, 0u, 0u, 0u});
    Require(outcomes.back().pipeline == outcomes.front().pipeline && outcomes.back().spirv == outcomes.front().spirv, "the same null V# made two xyzw modules");
    const auto runtime = FormattedReadOnlyFields();
    for (std::size_t index = 0; index < others.size(); ++index) {
        const bool shared = SameKeyedFields(others[index], GameNull, runtime);
        Require((outcomes[index + 1u].pipeline == outcomes.front().pipeline) == shared, std::string("a null V# with other DST_SELs or another format ") + (shared ? "did not share" : "shared") + " the first null V#'s xyzw module, with " + KeyedFieldsName(shared));
    }
}

std::array<std::uint32_t, 4> StridedRawDescriptor() {
    const auto address = reinterpret_cast<std::uintptr_t>(RawInput.data());
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu) | (RawStride << 16u), Lanes, 0x00005204u};
}

void NullRawReadOnly(AgcDriver::VulkanDevice& device, Mode mode) {
    const auto& code = RawCodes[static_cast<std::size_t>(mode)];
    const bool word1 = RuntimeRawField("APS5_NO_RUNTIME_BUFFER_STRIDE");
    const bool word3 = RuntimeRawField("APS5_NO_RUNTIME_BUFFER_FORMAT");
    const auto expect = [&](const std::array<std::uint32_t, 4>& descriptor, const std::string& name) {
        for (std::uint32_t index = 0; index < RawInput.size(); ++index) RawInput[index] = Pattern(index) ^ 0x5a5a5a5au;
        auto outcome = Dispatch(device, code, descriptor, name, mode);
        const bool present = descriptor[2] != 0u && (descriptor[0] != 0u || (descriptor[1] & 0xffffu) != 0u);
        const auto stride = (descriptor[1] >> 16u) & 0x3fffu;
        for (std::uint32_t lane = 0; lane < Lanes; ++lane) {
            Require(Input[lane] == Pattern(lane) && RawInput[lane] == (Pattern(lane) ^ 0x5a5a5a5au), name + ": a load changed its backing memory");
            const auto expected = present ? RawInput[lane * stride / 4u] : 0u;
            Require(Output[lane] == expected, name + ": lane " + std::to_string(lane) + " buffer_load_dword idxen is " + Hex(Output[lane]) + ", expected " + Hex(expected));
        }
        return outcome;
    };
    const auto same = [](const Outcome& left, const Outcome& right) { return left.pipeline == right.pipeline && left.spirv == right.spirv; };
    const RuntimeFields runtime{word1, word3, RuntimeRawField("APS5_NO_RUNTIME_BUFFER_ALIGNMENT")};
    const auto plainWords = Descriptor(RawInput.data(), Lanes * RawStride, Format32UInt);
    const auto plain = expect(plainWords, "raw read-only bound V# without a stride");
    const auto strided = expect(StridedRawDescriptor(), "raw read-only bound V# with a stride of 16 and dword 3 0x5204");
    Require(same(strided, plain) == (word1 && word3), std::string("raw read-only: the two bound V#s ") + (word1 && word3 ? "got different modules although the slot's dword 1 and dword 3 are read at run time" : "shared a module although dword 1 or dword 3 is a specialization constant"));
    for (const auto& [descriptor, name] : {std::pair{GameNull, std::string("raw read-only null V#")}, std::pair{ZeroNull, std::string("raw read-only zero V#")}, std::pair{Descriptor(nullptr, InputBytes, Format32UInt), std::string("raw read-only zero address with records")}, std::pair{Descriptor(RawInput.data(), 0u, Format32UInt), std::string("raw read-only zero records with backing memory")}}) {
        const auto absent = expect(descriptor, name);
        const bool plainKey = SameKeyedFields(descriptor, plainWords, runtime);
        Require(same(absent, plain) == plainKey, name + (plainKey ? " did not get" : " got") + " the module of the bound V# without a stride, with " + KeyedFieldsName(plainKey));
        const bool stridedKey = SameKeyedFields(descriptor, StridedRawDescriptor(), runtime);
        Require(same(absent, strided) == stridedKey, name + (stridedKey ? " did not get" : " got") + " the module of the strided bound V#, with " + KeyedFieldsName(stridedKey));
    }
    const auto again = expect(StridedRawDescriptor(), "raw read-only strided bound V# after the null ones");
    Require(same(again, strided), "raw read-only: the strided bound slot changed modules after a null V#");
    std::printf("null buffer specialization: a raw read-only slot, null and bound (dword 1 %s, dword 3 %s): %s\n", word1 ? "at run time" : "a constant", word3 ? "at run time" : "a constant", word1 && word3 ? "one module" : "more than one module");
}

bool RuntimeTypedField() {
    return RuntimeRawField("APS5_NO_RUNTIME_BUFFER_FORMAT") && std::getenv("APS5_RUNTIME_TYPED_BUFFER_FORMAT") != nullptr;
}

bool RuntimeFormattedField() {
    return RuntimeRawField("APS5_NO_RUNTIME_BUFFER_FORMAT") && std::getenv("APS5_NO_RUNTIME_FORMATTED_BUFFER_FORMAT") == nullptr;
}

bool Present(const std::array<std::uint32_t, 4>& descriptor) {
    return descriptor[2] != 0u && (descriptor[0] != 0u || (descriptor[1] & 0xffffu) != 0u);
}

bool Same(const Outcome& left, const Outcome& right) {
    return left.pipeline == right.pipeline && left.spirv == right.spirv;
}

std::array<std::uint32_t, 4> WithBoundsMode(std::array<std::uint32_t, 4> descriptor, std::uint32_t mode) {
    descriptor[3] = (descriptor[3] & ~(3u << 28u)) | (mode << 28u);
    return descriptor;
}

const std::array<std::pair<std::array<std::uint32_t, 4>, const char*>, 4> OtherNulls{{
    {ZeroNull, "zero V#"}, {FloatNull, "32_FLOAT null V#"}, {Descriptor(nullptr, InputBytes, Format32UInt), "zero address with records"}, {Descriptor(Input.data(), 0u, Format32UInt), "zero records with backing memory"},
}};

void NullTypedReadOnly(AgcDriver::VulkanDevice& device, Mode mode) {
    const auto& code = TypedLoadCodes[static_cast<std::size_t>(mode)];
    const bool word3 = RuntimeTypedField();
    const auto expect = [&](const std::array<std::uint32_t, 4>& descriptor, const std::string& name) {
        auto outcome = Dispatch(device, code, descriptor, name, mode);
        for (std::uint32_t lane = 0; lane < Lanes; ++lane) {
            Require(Input[lane] == Pattern(lane), name + ": a load changed its backing memory");
            const auto expected = Present(descriptor) ? Input[lane] : 0u;
            Require(Output[lane] == expected, name + ": lane " + std::to_string(lane) + " tbuffer_load_format_x 32_UINT is " + Hex(Output[lane]) + ", expected " + Hex(expected));
        }
        return outcome;
    };
    const auto bound = Descriptor(Input.data(), InputBytes, Format32UInt);
    const auto absent = expect(GameNull, "tbuffer-only read-only null V# before any bound one");
    const auto first = expect(bound, "tbuffer-only read-only bound V#");
    const RuntimeFields runtime{RuntimeRawField("APS5_NO_RUNTIME_BUFFER_STRIDE"), word3, RuntimeRawField("APS5_NO_RUNTIME_BUFFER_ALIGNMENT")};
    const bool boundKey = SameKeyedFields(bound, GameNull, runtime);
    Require(Same(first, absent) == boundKey, std::string("tbuffer-only read-only: the bound V# after the null one ") + (boundKey ? "got another module" : "shared its module") + ", with " + KeyedFieldsName(boundKey));
    for (const auto& [descriptor, kind] : OtherNulls) {
        const auto name = std::string("tbuffer-only read-only ") + kind;
        const bool shared = SameKeyedFields(descriptor, GameNull, runtime);
        Require(Same(expect(descriptor, name), absent) == shared, name + (shared ? " did not specialize as" : " specialized as") + " the first null V#, with " + KeyedFieldsName(shared));
    }
    const auto records = expect(WithBoundsMode(bound, 2u), "tbuffer-only read-only bound V# with the records-only bounds mode");
    Require(Same(records, first) == word3, std::string("tbuffer-only read-only: the bound V# with another bounds mode ") + (word3 ? "got another module although the slot's dword 3 is read at run time" : "shared its module although dword 3 is a specialization constant"));
    const auto reformatted = expect(Descriptor(Input.data(), InputBytes, Format16UInt), "tbuffer-only read-only bound V# with the format 16_UINT in dword 3");
    if (word3) Require(Same(reformatted, first), "tbuffer-only read-only: the bound V# with another dword 3 format got another module although the slot's dword 3 is read at run time");
    const auto again = expect(GameNull, "tbuffer-only read-only null V# after the bound ones");
    Require(Same(again, absent), "tbuffer-only read-only: a null V# changed modules after the slot was bound");
    std::printf("null buffer specialization: a tbuffer-only read-only slot, null and bound (dword 3 %s): %s\n", word3 ? "at run time" : "a constant", word3 ? "one module" : "more than one module");
}

void NullTypedWritten(AgcDriver::VulkanDevice& device, Mode mode) {
    const auto& code = TypedStoreCodes[static_cast<std::size_t>(mode)];
    const bool word3 = RuntimeTypedField();
    const auto expect = [&](const std::array<std::uint32_t, 4>& descriptor, const std::string& name) {
        auto outcome = Dispatch(device, code, descriptor, name, mode);
        for (std::uint32_t lane = 0; lane < Lanes; ++lane) {
            const auto expected = Present(descriptor) ? lane * 4u : Pattern(lane);
            Require(Input[lane] == expected, name + ": lane " + std::to_string(lane) + " tbuffer_store_format_x 32_UINT left " + Hex(Input[lane]) + ", expected " + Hex(expected));
        }
        return outcome;
    };
    const auto bound = Descriptor(Input.data(), InputBytes, Format32UInt);
    const auto absent = expect(GameNull, "tbuffer-only written null V# before any bound one");
    const auto first = expect(bound, "tbuffer-only written bound V#");
    const RuntimeFields runtime{RuntimeRawField("APS5_NO_RUNTIME_BUFFER_STRIDE"), word3, RuntimeRawField("APS5_NO_RUNTIME_BUFFER_ALIGNMENT") && std::getenv("APS5_RUNTIME_WRITTEN_BUFFER_ALIGNMENT") != nullptr};
    const bool boundKey = SameKeyedFields(bound, GameNull, runtime);
    Require(Same(first, absent) == boundKey, std::string("tbuffer-only written: the bound V# after the null one ") + (boundKey ? "got another module" : "shared its module") + ", with " + KeyedFieldsName(boundKey));
    for (const auto& [descriptor, kind] : OtherNulls) {
        const auto name = std::string("tbuffer-only written ") + kind;
        const bool shared = SameKeyedFields(descriptor, GameNull, runtime);
        Require(Same(expect(descriptor, name), absent) == shared, name + (shared ? " did not specialize as" : " specialized as") + " the first null V#, with " + KeyedFieldsName(shared));
    }
    const auto records = expect(WithBoundsMode(bound, 2u), "tbuffer-only written bound V# with the records-only bounds mode");
    Require(Same(records, first) == word3, std::string("tbuffer-only written: the bound V# with another bounds mode ") + (word3 ? "got another module although the slot's dword 3 is read at run time" : "shared its module although dword 3 is a specialization constant"));
    const auto again = expect(GameNull, "tbuffer-only written null V# after the bound ones");
    Require(Same(again, absent), "tbuffer-only written: a null V# changed modules after the slot was bound");
    std::printf("null buffer specialization: a tbuffer-only written slot, null and bound (dword 3 %s): %s\n", word3 ? "at run time" : "a constant", word3 ? "one module" : "more than one module");
}

std::array<std::uint32_t, 4> VectorDescriptor(std::uint32_t format) {
    const auto address = reinterpret_cast<std::uintptr_t>(VectorInput.data());
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), static_cast<std::uint32_t>(sizeof(VectorInput)), 0x31000204u | (format << 12u)};
}

void FormattedReadOnly(AgcDriver::VulkanDevice& device, Mode mode) {
    const auto& code = FormattedVectorCodes[static_cast<std::size_t>(mode)];
    const bool word3 = RuntimeFormattedField();
    const auto value = [](std::uint32_t index) { return (Pattern(index) & 0x807fffffu) | 0x3f000000u; };
    const auto expect = [&](const std::array<std::uint32_t, 4>& descriptor, const std::string& name, std::uint32_t mask, std::uint32_t one) {
        for (std::uint32_t index = 0; index < VectorInput.size(); ++index) VectorInput[index] = value(index);
        auto outcome = Dispatch(device, code, descriptor, name, mode);
        const bool present = Present(descriptor);
        for (std::uint32_t lane = 0; lane < Lanes; ++lane) {
            Require(VectorInput[lane * 4u] == value(lane * 4u), name + ": a load changed its backing memory");
            for (std::uint32_t component = 0; component < 4u; ++component) {
                const auto expected = !present ? 0u : component == 0u ? VectorInput[lane * 4u] & mask : component == 3u ? one : 0u;
                const auto actual = Output[lane * 4u + component];
                Require(actual == expected, name + ": lane " + std::to_string(lane) + " buffer_load_format_xyzw component " + std::to_string(component) + " is " + Hex(actual) + ", expected " + Hex(expected));
            }
        }
        return outcome;
    };
    const auto absent = expect(GameNull, "buffer_load_format read-only null V# before any bound one", 0u, 0u);
    const auto bound = expect(VectorDescriptor(Format32UInt), "buffer_load_format read-only bound V# 32_UINT with DST_SEL X,0,0,1", 0xffffffffu, 1u);
    const auto runtime = FormattedReadOnlyFields();
    const bool boundKey = SameKeyedFields(VectorDescriptor(Format32UInt), GameNull, runtime);
    Require(Same(bound, absent) == boundKey, std::string("buffer_load_format read-only: the bound V# after the null one ") + (boundKey ? "got another module" : "shared its module") + ", with " + KeyedFieldsName(boundKey));
    const auto narrow = expect(VectorDescriptor(Format16UInt), "buffer_load_format read-only bound V# 16_UINT with DST_SEL X,0,0,1", 0xffffu, 1u);
    Require(Same(narrow, bound) == word3, std::string("buffer_load_format read-only: the 16_UINT V# ") + (word3 ? "got another module than the 32_UINT V# although the slot's dword 3 is read at run time" : "shared the 32_UINT V#'s module although dword 3 is a specialization constant"));
    const auto floating = expect(VectorDescriptor(Format32Float), "buffer_load_format read-only bound V# 32_FLOAT with DST_SEL X,0,0,1", 0xffffffffu, 0x3f800000u);
    Require(Same(floating, bound) == word3, std::string("buffer_load_format read-only: the 32_FLOAT V# ") + (word3 ? "got another module than the 32_UINT V# although the slot's dword 3 is read at run time" : "shared the 32_UINT V#'s module although dword 3 is a specialization constant"));
    const auto again = expect(ZeroNull, "buffer_load_format read-only zero V# after the bound ones", 0u, 0u);
    const bool zeroKey = SameKeyedFields(ZeroNull, GameNull, runtime);
    Require(Same(again, absent) == zeroKey, std::string("buffer_load_format read-only: a zero V# after the slot was bound ") + (zeroKey ? "did not specialize as" : "specialized as") + " the first null V#, with " + KeyedFieldsName(zeroKey));
    std::printf("null buffer specialization: a read-only slot with buffer_load_format, null and bound with three formats (dword 3 %s): %s\n", word3 ? "at run time" : "a constant", word3 ? "one module" : "more than one module");
}

void NullAtomic(AgcDriver::VulkanDevice& device, Mode mode) {
    const auto& code = AtomicCodes[static_cast<std::size_t>(mode)];
    static_cast<void>(Dispatch(device, code, Descriptor(Input.data(), InputBytes, Format32UInt), "bound atomic", mode));
    for (std::uint32_t lane = 0; lane < Lanes; ++lane) {
        Require(Output[lane] == Pattern(lane), "bound atomic: lane " + std::to_string(lane) + " returned " + Hex(Output[lane]) + ", expected " + Hex(Pattern(lane)));
        Require(Input[lane] == Pattern(lane) + 5u, "bound atomic: lane " + std::to_string(lane) + " left " + Hex(Input[lane]) + ", expected " + Hex(Pattern(lane) + 5u));
    }
    for (const auto& [descriptor, name] : {std::pair{Descriptor(Input.data(), 0u, Format32UInt), std::string("zero-record atomic")}, std::pair{GameNull, std::string("null V# atomic")}}) {
        static_cast<void>(Dispatch(device, code, descriptor, name, mode));
        for (std::uint32_t lane = 0; lane < Lanes; ++lane) {
            Require(Output[lane] == 0u, name + ": lane " + std::to_string(lane) + " returned " + Hex(Output[lane]) + ", expected 0");
            Require(Input[lane] == Pattern(lane), name + ": lane " + std::to_string(lane) + " changed its backing memory to " + Hex(Input[lane]));
        }
    }
}

void NullBoundNullAtomicOr(AgcDriver::VulkanDevice& device, Mode mode) {
    const auto& code = AtomicOrCodes[static_cast<std::size_t>(mode)];
    const bool word3 = RuntimeRawField("APS5_NO_RUNTIME_BUFFER_FORMAT");
    const auto bound = Descriptor(Input.data(), InputBytes, Format32UInt);
    Require((bound[0] & 3u) == 0u && (bound[2] & 3u) == 0u && ((bound[1] >> 16u) & 0x3fffu) == 0u, "atomic OR: the bound V# is not an aligned base without a stride or a size tail");
    const auto absent = [&](const std::string& name) {
        auto outcome = Dispatch(device, code, GameNull, name, mode);
        for (std::uint32_t lane = 0; lane < Lanes; ++lane) {
            Require(Output[lane] == 0u, name + ": lane " + std::to_string(lane) + " returned " + Hex(Output[lane]) + ", expected 0");
            Require(Input[lane] == Pattern(lane), name + ": lane " + std::to_string(lane) + " changed its backing memory to " + Hex(Input[lane]));
        }
        return outcome;
    };
    const auto same = [](const Outcome& left, const Outcome& right) { return left.pipeline == right.pipeline && left.spirv == right.spirv; };
    const auto first = absent("atomic OR null V# before any bound slot");
    const auto written = Dispatch(device, code, bound, "atomic OR bound V#", mode);
    for (std::uint32_t lane = 0; lane < Lanes; ++lane) {
        Require(Output[lane] == Pattern(lane), "atomic OR bound V#: lane " + std::to_string(lane) + " returned " + Hex(Output[lane]) + ", expected " + Hex(Pattern(lane)));
        Require(Input[lane] == (Pattern(lane) | 5u), "atomic OR bound V#: lane " + std::to_string(lane) + " left " + Hex(Input[lane]) + ", expected " + Hex(Pattern(lane) | 5u));
    }
    const auto last = absent("atomic OR null V# after the slot was bound");
    Require(same(last, first), "atomic OR: the null V# changed modules after a dispatch bound the slot");
    const RuntimeFields runtime{RuntimeRawField("APS5_NO_RUNTIME_BUFFER_STRIDE"), word3, RuntimeRawField("APS5_NO_RUNTIME_BUFFER_ALIGNMENT") && std::getenv("APS5_RUNTIME_WRITTEN_BUFFER_ALIGNMENT") != nullptr};
    const bool boundKey = SameKeyedFields(bound, GameNull, runtime);
    Require(same(written, first) == boundKey, std::string("atomic OR: the bound V# ") + (boundKey ? "did not get" : "got") + " the null V#'s module, with " + KeyedFieldsName(boundKey));
    std::printf("null buffer specialization: an atomic OR slot, null, bound and null (dword 3 %s): %s\n", word3 ? "at run time" : "a constant", same(written, first) ? "one module" : "two modules");
}

}

int main(int argc, char** argv) {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        std::printf("null buffer specialization registrationModules=%d\n", device->Target().registrationModules);
        for (const auto mode : {Mode::Direct, Mode::Captured, Mode::Prepared}) {
            if (argc > 1 && ((std::string(argv[1]) == "--captured" && mode != Mode::Captured) || (std::string(argv[1]) == "--prepared" && mode != Mode::Prepared))) continue;
            BoundThenNull(*device, mode);
            NullThenBound(*device, mode);
            NullFormattedVector(*device, mode);
            NullAtomic(*device, mode);
            NullRawReadOnly(*device, mode);
            NullBoundNullAtomicOr(*device, mode);
            NullTypedReadOnly(*device, mode);
            NullTypedWritten(*device, mode);
            FormattedReadOnly(*device, mode);
            std::printf("null buffer specialization mode=%u passed\n", static_cast<unsigned>(mode));
        }
        std::puts("null buffer specialization tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
