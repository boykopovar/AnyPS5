// agc_shader_replay <shader_*.req>...: replays compute recompile requests the driver saved with
// APS5_DUMP_SHADERS=1, running the same resource analysis and recompile steps without the game.
#include "ControlFlow/GraphBuilder.hpp"
#include "ControlFlow/RequestSerializer.hpp"
#include "ControlFlow/Structurizer.hpp"
#include "Optimization/ResourceMaterializer.hpp"
#include "Optimization/ResourceProgram.hpp"
#include "Optimization/RequestMemoryView.hpp"
#include "PipelineSpecialization.hpp"
#include "Recompiler.hpp"
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"

#include <spirv/unified1/spirv.hpp>

#if ANYPS5_ENABLE_SPIRV_TOOLS
#include "spirv-tools/libspirv.hpp"
#endif

#include <algorithm>
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#endif

namespace {

std::string Display(const std::filesystem::path& path) {
    try {
        return path.string();
    } catch (const std::exception&) {
        return "(unprintable path)";
    }
}

std::string ReadText(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    std::ostringstream stream;
    stream << file.rdbuf();
    auto text = stream.str();
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r' || text.back() == ' ')) text.pop_back();
    return text;
}

// The error text without the serialized request that Recompile appends.
std::string FirstLine(const std::string& text) {
    const auto request = text.find("\nRecompileRequest:");
    auto shown = request == std::string::npos ? text : text.substr(0, request);
    if (shown.size() > 2000) shown.resize(2000);
    return shown;
}

const char* SwitchState(bool on) {
    return on ? "on" : "off";
}

const char* GraphicsFieldsState(std::uint32_t mode) {
    return mode == ShaderRecompiler::RuntimeGraphicsFieldsAll ? "on" : mode == ShaderRecompiler::RuntimeGraphicsFieldsStride ? "stride" : "off";
}

bool DescriptorFieldsCaptured(const ShaderRecompiler::DeserializedRequest& request) {
    return request.runtimeDescriptorFields.value_or(request.request.target.descriptorLimits.has_value());
}

const char* GraphicsFieldsEnvironment() {
    using namespace ShaderRecompiler::PipelineSpecialization;
    const char* value = RuntimeGraphicsFieldsValue(std::getenv(RuntimeGraphicsFieldsSwitch));
    return value == nullptr ? "off" : std::string_view(value) == RuntimeGraphicsStrideValue ? "stride" : "on";
}

const char* GraphicsFieldsCurrent() {
    using namespace ShaderRecompiler::PipelineSpecialization;
    return !RuntimeGraphicsFields(false) ? "off" : RuntimeGraphicsFormats(false) ? "on" : "stride";
}

void FollowCapturedSwitch(const char* name, const std::vector<const char*>& captured, const char* environment, std::size_t kept = 0) {
    if (captured.empty()) return;
    std::vector<std::string_view> seen;
    for (const char* state : captured) {
        if (std::ranges::find(seen, std::string_view(state)) == seen.end()) seen.emplace_back(state);
    }
    const auto rank = [](std::string_view state) { return state == "on" ? 0 : state == "stride" ? 1 : 2; };
    std::ranges::sort(seen, {}, rank);
    if (seen.size() > 1u) {
        std::string modes;
        for (std::size_t index = 0; index < seen.size(); ++index) {
            if (index != 0u) modes += index + 1u == seen.size() ? (seen.size() == 2u ? " and " : ", and ") : ", ";
            modes += seen[index];
        }
        std::printf("warning: the requests were captured with %s %s%s; each is replayed with it %s, as the environment sets it\n", name, seen.size() == 2u ? "both " : "", modes.c_str(), environment);
        return;
    }
    const std::string_view state = captured.front();
    if (state == environment) return;
    if (kept != 0u) {
        std::printf("warning: the requests were captured with %s %s, and %zu graphics request%s without a mode keep%s it %s from the environment; each is replayed with it %s, as the environment sets it\n", name, captured.front(), kept, kept == 1u ? "" : "s", kept == 1u ? "s" : "", environment, environment);
        return;
    }
    const char* value = state == "off" ? "" : state == "stride" ? "stride" : "1";
#ifdef _WIN32
    const bool set = _putenv_s(name, value) == 0;
#else
    const bool set = (*value == '\0' ? unsetenv(name) : setenv(name, value, 1)) == 0;
#endif
    if (!set) throw std::runtime_error(std::string("cannot set ") + name + " to follow the requests");
    std::printf("the requests include a capture with %s %s; replaying them with it %s\n", name, captured.front(), captured.front());
}

bool FollowCapturedRuntimeDescriptorFields(const std::vector<std::filesystem::path>& on, const std::vector<std::filesystem::path>& off) {
    using namespace ShaderRecompiler::PipelineSpecialization;
    const char* environment = std::getenv(RuntimeDescriptorFieldsSwitch);
    if (!on.empty() && !off.empty()) {
        std::printf("%s: %zu request%s captured with %s on and %zu with it off\n", environment == nullptr ? "error" : "warning", on.size(), on.size() == 1u ? " was" : "s were", RuntimeDescriptorFieldsSwitch, off.size());
        for (const auto& path : on) std::printf("  on: %s\n", Display(path).c_str());
        for (const auto& path : off) std::printf("  off: %s\n", Display(path).c_str());
        if (environment == nullptr) {
            std::printf("one replay reads %s once, so it cannot replay both; replay each group separately, or set %s to replay them all under one setting\n", RuntimeDescriptorFieldsSwitch, RuntimeDescriptorFieldsSwitch);
            return false;
        }
        std::printf("replaying them all with it %s, as the environment sets it\n", SwitchState(SwitchOn(RuntimeDescriptorFieldsSwitch)));
        return true;
    }
    if (on.empty() || environment != nullptr) return true;
#ifdef _WIN32
    const bool set = _putenv_s(RuntimeDescriptorFieldsSwitch, "1") == 0;
#else
    const bool set = setenv(RuntimeDescriptorFieldsSwitch, "1", 1) == 0;
#endif
    if (!set) throw std::runtime_error(std::string("cannot set ") + RuntimeDescriptorFieldsSwitch + " to follow the requests");
    std::printf("the requests include a capture with %s on; replaying them with it on\n", RuntimeDescriptorFieldsSwitch);
    return true;
}

bool FollowCapturedSwitches(std::span<const std::filesystem::path> paths) {
    using namespace ShaderRecompiler::PipelineSpecialization;
    std::vector<std::filesystem::path> descriptorOn;
    std::vector<std::filesystem::path> descriptorOff;
    std::vector<const char*> graphicsFields;
    std::size_t keptGraphics = 0;
    for (const auto& path : paths) {
        try {
            const auto request = ShaderRecompiler::RequestSerializer{}.Deserialize(ReadText(path));
            (DescriptorFieldsCaptured(request) ? descriptorOn : descriptorOff).push_back(path);
            if (request.request.shader.stage == ShaderRecompiler::ShaderStage::Compute) continue;
            if (request.runtimeGraphicsFields.has_value()) graphicsFields.push_back(GraphicsFieldsState(*request.runtimeGraphicsFields));
            else ++keptGraphics;
        } catch (const std::exception&) {
        }
    }
    if (!FollowCapturedRuntimeDescriptorFields(descriptorOn, descriptorOff)) return false;
    FollowCapturedSwitch(RuntimeGraphicsFieldsSwitch, graphicsFields, GraphicsFieldsEnvironment(), keptGraphics);
    return true;
}

bool g_disassemble = false;
bool g_assembly = false;
bool g_memory = false;
bool g_spirv = false;
bool g_prepare = false;
bool g_materialize = false;
bool g_graph = false;
bool g_maintenance8 = false;
bool g_robust2 = false;
bool g_waveLdsMemoryBarriers = false;
bool g_deviceScopeLdsMemoryBarriers = false;
bool g_ldsLockFences = false;
bool g_deviceAtomicWorkgroupMemoryBarriers = false;
bool g_shaderFma = false;
bool g_f16HostNans = false;
bool g_spannedShuffleThroughMemory = false;
bool g_twoLaneSpanReadInline = false;
bool g_shaderInt16 = false;
bool g_code = false;
bool g_float16WidenNans = false;
bool g_float16NarrowNans = false;

bool OutputSpirv(const std::filesystem::path& path, std::span<const std::uint32_t> spirv) {
    if (g_spirv) {
        auto name = path.filename();
        name += ".spv";
        std::ofstream file(name, std::ios::binary);
        file.write(reinterpret_cast<const char*>(spirv.data()), static_cast<std::streamsize>(spirv.size_bytes()));
        file.close();
        if (!file) {
            std::printf("  could not write %s\n", Display(name).c_str());
            return false;
        }
    }
#if ANYPS5_ENABLE_SPIRV_TOOLS
    if (g_disassemble) {
        spvtools::SpirvTools tools(SPV_ENV_VULKAN_1_2);
        std::string text;
        if (!tools.Disassemble(spirv.data(), spirv.size(), &text, SPV_BINARY_TO_TEXT_OPTION_FRIENDLY_NAMES)) {
            std::printf("  could not disassemble SPIR-V\n");
            return false;
        }
        std::printf("%s\n", text.c_str());
    }
#else
    if (g_disassemble) std::printf("  (--dis needs ANYPS5_ENABLE_SPIRV_TOOLS=ON)\n");
#endif
    return true;
}

bool Replay(const std::filesystem::path& path) {
    auto request = ShaderRecompiler::RequestSerializer{}.Deserialize(ReadText(path));
    if (const bool captured = DescriptorFieldsCaptured(request), replayed = ShaderRecompiler::PipelineSpecialization::RuntimeDescriptorFields(true); captured != replayed) {
        std::printf("%s: warning: captured with %s %s, replayed with it %s\n", Display(path).c_str(), ShaderRecompiler::PipelineSpecialization::RuntimeDescriptorFieldsSwitch, SwitchState(captured), SwitchState(replayed));
    }
    if (const auto* captured = request.runtimeGraphicsFields.has_value() && request.request.shader.stage != ShaderRecompiler::ShaderStage::Compute ? GraphicsFieldsState(*request.runtimeGraphicsFields) : GraphicsFieldsCurrent(); std::string_view(captured) != GraphicsFieldsCurrent()) {
        std::printf("%s: warning: captured with %s %s, replayed with it %s\n", Display(path).c_str(), ShaderRecompiler::PipelineSpecialization::RuntimeGraphicsFieldsSwitch, captured, GraphicsFieldsCurrent());
    }
    if (g_maintenance8) request.request.target.nonConstantImageOffsets = true;
    if (g_robust2) request.request.target.robustBufferAccess2 = true;
    if (g_waveLdsMemoryBarriers) request.request.target.waveLdsMemoryBarriers = true;
    if (g_deviceScopeLdsMemoryBarriers) request.request.target.deviceScopeLdsMemoryBarriers = true;
    if (g_ldsLockFences) request.request.target.ldsLockFences = true;
    if (g_deviceAtomicWorkgroupMemoryBarriers) request.request.target.deviceAtomicWorkgroupMemoryBarriers = true;
    if (g_f16HostNans) request.request.target.float16HostNans = true;
    if (g_spannedShuffleThroughMemory) request.request.target.spannedShuffleThroughMemory = true;
    if (g_twoLaneSpanReadInline) request.request.target.twoLaneSpanReadInline = true;
    if (g_shaderFma) {
        request.supportedCapabilities.push_back(spv::CapabilityFMAKHR);
        request.supportedExtensions.push_back("SPV_KHR_fma");
        request.request.target.supportedCapabilities = request.supportedCapabilities;
        request.request.target.supportedExtensions = request.supportedExtensions;
    }
    if (g_shaderInt16) {
        request.supportedCapabilities.push_back(spv::CapabilityInt16);
        request.request.target.supportedCapabilities = request.supportedCapabilities;
    }
    if (g_float16WidenNans) request.request.target.float16WidenNans = true;
    if (g_float16NarrowNans) request.request.target.float16NarrowNans = true;
    std::printf("%s: %zu code words, %zu user data, %zu memory regions, wave%u\n", Display(path).c_str(), request.request.shader.code.size(), request.request.context.userData.size(), request.request.context.memory.size(), request.request.context.waveSize);
    if (request.request.context.compute.has_value()) {
        const auto& compute = *request.request.context.compute;
        std::printf("  compute: threads %ux%ux%u, lds %u dwords, group ids %d%d%d, tg size %d, thread id components %u\n", compute.numThreads[0], compute.numThreads[1], compute.numThreads[2], compute.ldsSizeDwords, compute.groupIdEnable[0], compute.groupIdEnable[1], compute.groupIdEnable[2], compute.tgSizeEnable, compute.threadIdComponentCount);
        if (compute.PartialGroups()) std::printf("  partial groups: dispatch of %ux%ux%u threads\n", compute.partialThreads[0], compute.partialThreads[1], compute.partialThreads[2]);
    }
    if (request.request.graphics.has_value()) {
        const auto& graphics = *request.request.graphics;
        std::printf("  graphics: %zu linked programs, draw %u indices of %u bytes at 0x%llx, %u instances\n", graphics.linkedPrograms.size(), graphics.draw.indexCount, graphics.draw.indexElementBytes, static_cast<unsigned long long>(graphics.draw.indexAddress), graphics.draw.instanceCount);
        if (graphics.mesh.has_value()) {
            const auto& mesh = *graphics.mesh;
            std::printf("  mesh: input primitive %u, %u primitives / %u vertices per group, max %u vertices / %u primitives, %u threads, lds %u dwords, provoking %u, ESGS item %u\n", mesh.inputPrimitive, mesh.primitivesPerGroup, mesh.verticesPerGroup, mesh.maxVertices, mesh.maxPrimitives, mesh.threadsPerGroup, mesh.ldsSizeDwords, mesh.provokingVertex, mesh.esgsItemSize);
        }
    }
    if (g_memory) {
        // --mem: the captured inputs. User data words are printed; each memory region is written to
        // mem_<code address>_<guest address>.bin next to the request for inspection with other tools.
        const auto& context = request.request.context;
        for (std::size_t i = 0; i < context.userData.size(); ++i) std::printf("  user[%zu] = 0x%08x\n", i, context.userData[i]);
        if (request.request.graphics.has_value()) {
            const auto& linked = request.request.graphics->linkedPrograms;
            for (std::size_t index = 0; index < linked.size(); ++index) {
                std::printf("  linked program %zu (stage %u, 0x%llx): user data base register %u, first user SGPR %u\n", index, static_cast<unsigned>(linked[index].binary.stage), static_cast<unsigned long long>(linked[index].binary.codeAddress), linked[index].userDataBaseRegister, linked[index].firstUserSgpr);
                for (std::size_t i = 0; i < linked[index].userData.size(); ++i) std::printf("    user[%zu] = 0x%08x\n", i, linked[index].userData[i]);
            }
        }
        if (context.pixel.has_value()) {
            const auto& pixel = *context.pixel;
            std::printf("  pixel: %u interpolators, SPI_PS_INPUT_ADDR 0x%08x, front face %s\n", pixel.interpolatorCount, pixel.inputAddr, !pixel.frontFace ? "unused" : pixel.frontFaceAllBits ? "all bits" : "float");
            for (std::uint32_t i = 0; i < std::min<std::uint32_t>(pixel.interpolatorCount, static_cast<std::uint32_t>(pixel.interpolatorSettings.size())); ++i) std::printf("    SPI_PS_INPUT_CNTL_%u = 0x%08x\n", i, pixel.interpolatorSettings[i]);
        }
        if (context.vertex.has_value()) {
            const auto& vertex = *context.vertex;
            const auto count = std::min<std::uint32_t>(vertex.resourcesNum, ShaderRecompiler::ShaderVertexStageInfo::MaxResources);
            std::printf("  vertex: %u fetched resources, fetch embedded %s\n", vertex.resourcesNum, vertex.fetchEmbedded ? "yes" : "no");
            for (std::uint32_t i = 0; i < count; ++i) {
                const auto& words = vertex.resources[i].fields;
                const auto& destination = vertex.resourcesDst[i];
                std::printf("    resource %u: V# %08x %08x %08x %08x, attribute %d, VGPR %d count %d, fetch index %u\n", i, words[0], words[1], words[2], words[3], destination.attrId, destination.registerStart, destination.registersNum, destination.fetchIndex);
            }
        }
        for (const auto& region : context.memory) {
            char name[96];
            std::snprintf(name, sizeof(name), "mem_%llx_%llx.bin", static_cast<unsigned long long>(request.request.shader.codeAddress), static_cast<unsigned long long>(region.guestAddress));
            if (std::FILE* file = std::fopen(name, "wb")) {
                std::fwrite(region.bytes.data(), 1, region.bytes.size(), file);
                std::fclose(file);
            }
            std::printf("  region 0x%llx + 0x%zx -> %s\n", static_cast<unsigned long long>(region.guestAddress), region.bytes.size(), name);
        }
    }
    if (g_code) {
        auto name = path.filename();
        name += ".code";
        const auto& code = request.request.shader.code;
        std::ofstream file(name, std::ios::binary);
        file.write(reinterpret_cast<const char*>(code.data()), static_cast<std::streamsize>(code.size() * sizeof(code[0])));
        if (!file) {
            std::printf("  could not write %s\n", Display(name).c_str());
            return false;
        }
        std::printf("  code -> %s\n", Display(name).c_str());
        if (request.request.graphics.has_value()) {
            const auto& linked = request.request.graphics->linkedPrograms;
            for (std::size_t index = 0; index < linked.size(); ++index) {
                auto linkedName = name;
                linkedName += ".linked" + std::to_string(index);
                const auto& linkedCode = linked[index].binary.code;
                std::ofstream linkedFile(linkedName, std::ios::binary);
                linkedFile.write(reinterpret_cast<const char*>(linkedCode.data()), static_cast<std::streamsize>(linkedCode.size() * sizeof(linkedCode[0])));
                if (!linkedFile) {
                    std::printf("  could not write %s\n", Display(linkedName).c_str());
                    return false;
                }
                std::printf("  linked program %zu (stage %u, 0x%llx) -> %s\n", index, static_cast<unsigned>(linked[index].binary.stage), static_cast<unsigned long long>(linked[index].binary.codeAddress), Display(linkedName).c_str());
            }
        }
    }
    if (g_assembly) {
        const auto program = ShaderRecompiler::RdnaInstructionDecoder{}.Decode(request.request.shader.code);
        // Raw first words carry what the text omits (branch offsets, waitcnt fields).
        for (const auto& instruction : program.instructions) std::printf("raw=%08x %s\n", instruction.rawWords[0], ShaderRecompiler::RdnaInstructionToString(instruction).c_str());
    }
    if (g_graph) {
        const auto program = ShaderRecompiler::RdnaInstructionDecoder{}.Decode(request.request.shader.code);
        auto graph = ShaderRecompiler::GraphBuilder{}.Build(program);
        std::printf("control flow graph:\n%s", ShaderRecompiler::GraphToString(graph).c_str());
        try {
            ShaderRecompiler::Structurizer{}.Structurize(graph);
            std::printf("structured control flow graph:\n%s", ShaderRecompiler::GraphToString(graph).c_str());
        } catch (const std::exception& error) {
            std::printf("  structurization failed: %s\n", FirstLine(error.what()).c_str());
            return false;
        }
    }
    if (!g_materialize) {
        try {
            auto program = ShaderRecompiler::PrepareResourceProgram(request.request);
            constexpr ShaderRecompiler::ResourceMaterializer materializer;
            static_cast<void>(materializer.ExtractPlan(program));
        } catch (const std::exception& error) {
            std::printf("  resource analysis failed: %s\n", FirstLine(error.what()).c_str());
            return false;
        }
    }
    if (g_prepare || g_materialize) {
        const char* phase = "prepare";
        for (bool retried = false;; retried = true) try {
            const auto handle = ShaderRecompiler::PrepareShader(request.request);
            std::printf("  prepared: %zu SPIR-V words\n", ShaderRecompiler::GetPreparedArtifact(*handle).spirv.size());
            if (g_materialize) {
                phase = "prepared invocation";
                const auto invocation = ShaderRecompiler::PreparedShaderInvocation::TryCreate(request.request, handle);
                if (!invocation.has_value()) throw std::runtime_error("request does not match its prepared shader");
                ShaderRecompiler::RequestMemoryView memory(request.request.context.memory);
                const auto runtime = memory.MakeRuntime(request.request.context.userData, request.request.shader.codeAddress);
                phase = "capture";
                const auto capture = invocation->Capture(runtime);
                phase = "materialize";
                const auto result = invocation->Materialize(*capture);
                std::printf("  materialized: %zu SPIR-V words\n", result->spirv.size());
                return OutputSpirv(path, result->spirv);
            }
            return OutputSpirv(path, ShaderRecompiler::GetPreparedArtifact(*handle).spirv);
        } catch (const ShaderRecompiler::NanSpeculationRetry& retry) {
            if (retried) {
                std::printf("  %s failed after the retry: %s\n", phase, FirstLine(retry.what()).c_str());
                return false;
            }
            std::printf("  %s failed with speculation, preparing again without it\n", phase);
        } catch (const std::exception& error) {
            std::printf("  %s failed: %s\n", phase, FirstLine(error.what()).c_str());
            return false;
        }
    }
    try {
        const auto result = ShaderRecompiler::Recompile(request.request);
        std::printf("  recompiled: %zu SPIR-V words\n", result.spirv.size());
        if (g_memory) {
            for (const auto& binding : result.bindings) {
                if (binding.role != ShaderRecompiler::DescriptorRole::GuestBuffers) continue;
                for (std::size_t i = 0; i + 4 <= binding.guestDescriptor.size(); i += 4) {
                    const auto* v = binding.guestDescriptor.data() + i;
                    const bool written = i / 4 >= binding.bufferWritten.size() || binding.bufferWritten[i / 4];
                    std::printf("  buffer %zu: V# %08x %08x %08x %08x%s\n", i / 4, v[0], v[1], v[2], v[3], written ? " written" : "");
                }
            }
        }
        return OutputSpirv(path, result.spirv);
    } catch (const std::exception& error) {
        std::printf("  recompile failed: %s\n", FirstLine(error.what()).c_str());
        return false;
    }
}

}

int main(int argc, char** argv) {
#ifdef _WIN32
    int wideCount = 0;
    wchar_t** wide = CommandLineToArgvW(GetCommandLineW(), &wideCount);
    if (wide == nullptr) return 2;
    const std::vector<std::filesystem::path> paths(wide, wide + wideCount);
    LocalFree(wide);
#else
    const std::vector<std::filesystem::path> paths(argv, argv + argc);
#endif
    std::vector<std::string> arguments;
    for (const auto& path : paths) {
        std::string argument;
        for (const auto unit : path.native()) argument.push_back(static_cast<unsigned>(unit) < 0x80 ? static_cast<char>(unit) : '\x7f');
        arguments.push_back(std::move(argument));
    }
    if (arguments.size() < 2) {
        std::fprintf(stderr, "usage: agc_shader_replay [--dis] [--asm] [--cfg] [--mem] [--spv] [--prepare] [--materialize] [--code] [--maintenance8] [--robust2] [--wave-lds-memory-barriers] [--device-scope-lds-memory-barriers] [--lds-lock-fences] [--device-atomic-workgroup-memory-barriers] [--shader-fma] [--shader-int16] [--f16-widen-nans] [--f16-narrow-nans] [--f16-host-nans] [--spanned-shuffle-memory] [--two-lane-span-read-inline] <shader.req>...\n  the driver writes shader_<address>.req files when APS5_DUMP_SHADERS is set; shader_<address>.prepare.req holds a request whose preparation failed before any resource capture, so replay it with --prepare\n");
        return 2;
    }
    int failures = 0;
    std::vector<std::filesystem::path> requests;
    for (std::size_t i = 1; i < arguments.size(); ++i) {
        if (!arguments[i].starts_with("--")) requests.push_back(paths[i]);
    }
    if (!FollowCapturedSwitches(requests)) return 2;
    for (std::size_t i = 1; i < arguments.size(); ++i) {
        if (arguments[i] == "--gcn") {
            ShaderRecompiler::SetGcnGuestShaders(true);
            continue;
        }
        if (arguments[i] == "--dis") {
            g_disassemble = true;
            continue;
        }
        if (arguments[i] == "--asm") {
            g_assembly = true;
            continue;
        }
        if (arguments[i] == "--cfg") {
            g_graph = true;
            continue;
        }
        if (arguments[i] == "--maintenance8") {
            g_maintenance8 = true;
            continue;
        }
        if (arguments[i] == "--robust2") {
            g_robust2 = true;
            continue;
        }
        if (arguments[i] == "--wave-lds-memory-barriers") {
            g_waveLdsMemoryBarriers = true;
            continue;
        }
        if (arguments[i] == "--device-scope-lds-memory-barriers") {
            g_deviceScopeLdsMemoryBarriers = true;
            continue;
        }
        if (arguments[i] == "--lds-lock-fences") {
            g_ldsLockFences = true;
            continue;
        }
        if (arguments[i] == "--device-atomic-workgroup-memory-barriers") {
            g_deviceAtomicWorkgroupMemoryBarriers = true;
            continue;
        }
        if (arguments[i] == "--shader-fma") {
            g_shaderFma = true;
            continue;
        }
        if (arguments[i] == "--shader-int16") {
            g_shaderInt16 = true;
            continue;
        }
        if (arguments[i] == "--f16-widen-nans") {
            g_float16WidenNans = true;
            continue;
        }
        if (arguments[i] == "--f16-narrow-nans") {
            g_float16NarrowNans = true;
            continue;
        }
        if (arguments[i] == "--f16-host-nans") {
            g_f16HostNans = true;
            continue;
        }
        if (arguments[i] == "--spanned-shuffle-memory") {
            g_spannedShuffleThroughMemory = true;
            continue;
        }
        if (arguments[i] == "--two-lane-span-read-inline") {
            g_twoLaneSpanReadInline = true;
            continue;
        }
        if (arguments[i] == "--mem") {
            g_memory = true;
            continue;
        }
        if (arguments[i] == "--code") {
            g_code = true;
            continue;
        }
        if (arguments[i] == "--prepare") {
            g_prepare = true;
            continue;
        }
        if (arguments[i] == "--materialize") {
            g_materialize = true;
            continue;
        }
        if (arguments[i] == "--spv") {
            g_spirv = true;
            continue;
        }
        try {
            if (!Replay(paths[i])) ++failures;
        } catch (const std::exception& error) {
            std::printf("%s: could not load request: %s\n", Display(paths[i]).c_str(), FirstLine(error.what()).c_str());
            ++failures;
        }
    }
    return failures == 0 ? 0 : 1;
}
