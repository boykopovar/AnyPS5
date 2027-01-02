#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Shaders/ShaderRegistry.hpp"
#include "prx/libSceAgcDriver/Execution/include/HostStall.hpp"
#include "prx/libSceAgcDriver/Execution/include/Mutex.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderRequestJournal.hpp"
#include "ControlFlow/RequestSerializer.hpp"
#include "Optimization/ResourceProgram.hpp"
#include "Optimization/TessellationLowering.hpp"
#include <cctype>
#include <charconv>
#include <atomic>
#include <chrono>
#include <sstream>
#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif
#include <cstdlib>
#include <functional>
#include <optional>
#include <string_view>

namespace AgcDriver::DriverDetail {

namespace {

class DrawPreparationClockPause {
public:
    explicit DrawPreparationClockPause(ShaderRecompiler::ShaderStage stage)
        : paused(HostStall::guestBlocking && stage != ShaderRecompiler::ShaderStage::Compute && enabled()) {
        if (paused) KernelPauseGuestClock_nid_no_patch();
    }
    ~DrawPreparationClockPause() {
        if (paused) KernelResumeGuestClock_nid_no_patch();
    }
    DrawPreparationClockPause(const DrawPreparationClockPause&) = delete;
    DrawPreparationClockPause& operator=(const DrawPreparationClockPause&) = delete;

private:
    static bool enabled() {
        static const bool active = [] {
            const char* value = std::getenv("APS5_PAUSE_CLOCK_FOR_PIPELINES");
            return value != nullptr && std::string_view(value) == "1";
        }();
        return active;
    }
    const bool paused;
};

std::string captureSession() {
#ifdef _WIN32
    const auto process = _getpid();
#else
    const auto process = getpid();
#endif
    return std::to_string(process) + "-" + std::to_string(std::chrono::system_clock::now().time_since_epoch().count());
}

std::optional<std::set<std::uint64_t>> selectedPrograms() {
    const char* value = std::getenv("APS5_DUMP_SHADERS");
    if (value == nullptr || std::string_view(value) == "1" || std::string_view(value) == "failed") return std::nullopt;
    std::set<std::uint64_t> programs;
    std::string_view rest(value);
    while (!rest.empty()) {
        const auto comma = rest.find(',');
        auto token = rest.substr(0, comma);
        rest = comma == std::string_view::npos ? std::string_view{} : rest.substr(comma + 1);
        if (token.starts_with("0x") || token.starts_with("0X")) token.remove_prefix(2);
        std::uint64_t address = 0;
        const auto [end, error] = std::from_chars(token.data(), token.data() + token.size(), address, 16);
        if (token.empty() || error != std::errc{} || end != token.data() + token.size()) return std::nullopt;
        programs.insert(address);
    }
    if (programs.empty()) return std::nullopt;
    return programs;
}

std::string requestDumpKey(std::string_view reason) {
    std::string key;
    if (reason.starts_with("shader 0x")) {
        const auto stage = reason.find(" stage ");
        const auto colon = reason.find(": ", stage);
        if (colon != std::string_view::npos) {
            key = reason.substr(stage, reason.find_first_of(" :", stage + 7) - stage);
            reason.remove_prefix(colon + 2);
        }
    }
    for (std::size_t index = 0; index < reason.size();) {
        const auto rest = reason.substr(index);
        const bool hash = rest.starts_with("hash=") && (index == 0 || (reason[index - 1] != '_' && !std::isalnum(static_cast<unsigned char>(reason[index - 1]))));
        const std::size_t marker = rest.starts_with("pc=") ? 3 : rest.starts_with("at pc ") ? 6 : hash ? 5 : 0;
        if (marker == 0) {
            key += reason[index++];
            continue;
        }
        key.append(rest.substr(0, marker));
        index += marker;
        if (reason.substr(index).starts_with("0x")) index += 2;
        while (index < reason.size() && std::isxdigit(static_cast<unsigned char>(reason[index]))) ++index;
    }
    return key;
}

}

int RequestDumpLimit() {
    static const int limit = [] { const char* text = std::getenv("APS5_SKIP_REQUEST_DUMPS"); return text ? std::atoi(text) : 8; }();
    return limit;
}

std::string CapRequestDump(std::uint64_t shader, const std::string& what, int limit) {
    const auto request = what.find("\nRecompileRequest");
    if (request == std::string::npos || limit < 0) return what;
    const auto reason = what.substr(0, request);
    const auto leftOut = reason + " (request left out; APS5_SKIP_REQUEST_DUMPS=-1 prints all, APS5_DUMP_SHADERS=failed writes failed requests to files)";
    if (limit == 0) return leftOut;
    static AgcDriver::Mutex mutex;
    static auto& printed = *new std::map<std::string, std::set<std::uint64_t>>;
    {
        std::lock_guard lock(mutex);
        auto& shaders = printed[requestDumpKey(reason)];
        if (shaders.size() < static_cast<std::size_t>(limit) && shaders.insert(shader).second) return what;
    }
    return leftOut;
}

std::shared_ptr<const ShaderRecompiler::SourceHandle> PrepareShaderWithDiagnostics(const ShaderRecompiler::RecompileRequest& request, ShaderRecompiler::ShaderPreparationContext* preparation) {
    const HostStall::Scope stall;
    std::exception_ptr failure;
    std::string dump;
    static const bool dumpInputs = std::getenv("APS5_DUMP_PREPARE_INPUTS") != nullptr;
    std::string inputDump;
    if (dumpInputs) {
        try {
            static const auto session = captureSession();
            static std::atomic<std::uint64_t> next{0};
            const auto suffix = ".input-" + session + "-" + std::to_string(next.fetch_add(1)) + ".prepare";
            inputDump = Driver::dumpRequest(request.shader.codeAddress, request, suffix);
            if (!inputDump.empty()) {
                std::fprintf(stderr, "[prepare-input] begin %s\n", inputDump.c_str());
                std::fflush(stderr);
            }
        } catch (const std::exception& error) {
            std::fprintf(stderr, "[prepare-input] capture failed: %s\n", error.what());
        }
    }
    try {
        std::shared_ptr<const ShaderRecompiler::SourceHandle> handle;
        {
            const DrawPreparationClockPause pause(request.shader.stage);
            handle = ShaderRecompiler::PrepareShader(request, preparation);
        }
        if (handle != nullptr && !ShaderRecompiler::DebugProbeActive() && !DriverOwnedProgram(request.shader.codeAddress)) {
            try {
                if (Graphics::ShaderRequestJournalEnabled()) Graphics::RecordShaderRequest(request);
            } catch (const std::exception& error) {
                static std::atomic<bool> journalErrorReported{false};
                if (!journalErrorReported.exchange(true, std::memory_order_relaxed)) {
                    std::fprintf(stderr, "[shader-request-journal] capture failed: %s\n", error.what());
                }
            }
        }
        if (!inputDump.empty()) std::fprintf(stderr, "[prepare-input] end %s\n", inputDump.c_str());
        return handle;
    } catch (...) {
        failure = std::current_exception();
        try {
            if (std::getenv("APS5_DUMP_SHADERS") != nullptr) dump = Driver::dumpRequest(request.shader.codeAddress, request, ".prepare");
        } catch (...) {}
    }
    try {
        std::rethrow_exception(failure);
    } catch (const ShaderRecompiler::TessellationConstantsRequired&) {
        throw;
    } catch (const std::exception& error) {
        std::ostringstream where;
        where << "shader 0x" << std::hex << request.shader.codeAddress << " stage " << static_cast<unsigned>(request.shader.stage);
        if (!dump.empty()) where << " (" << dump << ")";
        where << ": ";
        ShaderRecompiler::RethrowWithText(error, where.str() + error.what());
    }
}

void Driver::reportSkip(const char* kind, const std::string& what) {
    static AgcDriver::Mutex reportedMutex;
    static auto& reported = *new std::set<std::size_t>;
    static auto& requestDumps = *new std::map<std::string, int>;

    static const bool traceSkips = std::getenv("APS5_TRACE_SKIPS") != nullptr;
    static const int dumpLimit = [] { const char* text = std::getenv("APS5_SKIP_REQUEST_DUMPS"); return text ? std::atoi(text) : 8; }();
    static constexpr std::string_view marker = "\nRecompileRequest:\n";
    std::lock_guard lock(reportedMutex);
    std::string line;
    static bool announced = false;
    if (!announced) {
        announced = true;
        char text[160];
        if (dumpLimit < 0) {
            std::snprintf(text, sizeof(text), "[gpu] skip reports: one write each, RecompileRequest dumps uncapped (APS5_SKIP_REQUEST_DUMPS)\n");
        } else {
            std::snprintf(text, sizeof(text), "[gpu] skip reports: one write each, RecompileRequest dumps capped at %d per reason (APS5_SKIP_REQUEST_DUMPS)\n", dumpLimit);
        }
        line = text;
    }
    const std::string prefix = "[gpu] skipped " + std::string(kind);
    if (reported.insert(std::hash<std::string>{}(what)).second) {
        const auto request = what.find(marker);
        if (request == std::string::npos) {
            line += prefix + ": " + what + "\n";
        } else {
            const auto reason = what.substr(0, request);
            const auto suffix = what.find(' ', request + marker.size());
            auto& dumps = requestDumps[reason];
            if (dumpLimit < 0 || dumps < dumpLimit) {
                ++dumps;
                line += prefix + ": " + what + "\n";
            } else {
                if (dumps == dumpLimit) {
                    ++dumps;
                    line += prefix + ": further RecompileRequest dumps for \"" + reason + "\" are left out\n";
                }
                line += prefix + ": " + reason + " (request left out)" + (suffix == std::string::npos ? std::string() : what.substr(suffix)) + "\n";
            }
        }
    } else if (traceSkips) {
        line += prefix + " again: " + what.substr(0, 100) + "\n";
    }
    if (!line.empty()) std::fwrite(line.data(), 1, line.size(), stderr);
}

std::string Driver::dumpRequest(std::uint64_t address, const ShaderRecompiler::RecompileRequest& request, std::string_view suffix) {
    const char* policy = std::getenv("APS5_DUMP_SHADERS");
    if (policy != nullptr && std::string_view(policy) == "failed" && suffix != ".prepare" && suffix != "_failed") return {};
    static AgcDriver::Mutex dumpMutex;
    static auto& dumped = *new std::set<std::string>;
    char hex[32];
    std::snprintf(hex, sizeof(hex), "%llx", static_cast<unsigned long long>(address));
    const std::string name = "shader_" + std::string(hex) + std::string(suffix) + ".req";
    if (const auto selected = selectedPrograms(); selected.has_value() && !selected->contains(address)) return {};
    std::lock_guard lock(dumpMutex);
    if (!dumped.insert(name).second) return name;
    try {
        const auto text = ShaderRecompiler::RequestSerializer{}.Serialize(request);
        if (std::FILE* file = std::fopen(name.c_str(), "wb")) {
            const auto written = std::fwrite(text.data(), 1, text.size(), file);
            const auto closed = std::fclose(file);
            if (written != text.size() || closed != 0) {
                dumped.erase(name);
                std::fprintf(stderr, "[gpu] incomplete write to dump file %s (%zu of %zu bytes, close status %d)\n", name.c_str(), written, text.size(), closed);
                return {};
            }
        } else {
            dumped.erase(name);
            std::fprintf(stderr, "[gpu] could not open dump file %s for writing\n", name.c_str());
            return {};
        }
    } catch (const std::exception& error) {
        dumped.erase(name);
        std::fprintf(stderr, "[gpu] could not serialize request for 0x%llx: %s\n", static_cast<unsigned long long>(address), error.what());
        return {};
    }
    return name;
}

}
