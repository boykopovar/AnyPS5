#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <dlfcn.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <string_view>
#include <thread>

namespace {

std::string reenterFrom;
std::string reenterPath;
bool reenterFromThread = false;

[[noreturn]] void Fail(const char* message) {
    std::fprintf(stderr, "Guest deferred loader: %s\n", message);
    std::fflush(stderr);
    std::_Exit(EXIT_FAILURE);
}

void Write(const std::string& line) {
    const auto* path = std::getenv("ANYPS5_GUEST_MODULE_ARGS");
    if (!path) Fail("missing ANYPS5_GUEST_MODULE_ARGS");
    auto* file = std::fopen(path, "ab");
    if (!file) Fail("cannot open the event file");
    const auto written = std::fputs(line.c_str(), file);
    if (std::fclose(file) != 0 || written == EOF) Fail("cannot write an event");
}

void Load(const std::string& path, std::size_t loadArgs, const void* loadArgp) {
    int result = -1;
    const int id = sceKernelLoadStartModule(path.c_str(), loadArgs, loadArgp, 0, nullptr, &result);
    if (id < 0) Fail(("cannot load " + path).c_str());
    Write("load=" + std::filesystem::path(path).filename().string() + " result=" + std::to_string(result) + "\n");
}

}

extern "C" void APS5_VABI RecordArgs(std::size_t startArgs, const void* startArgp) {
    Dl_info info{};
    if (!::dladdr(__builtin_return_address(0), &info) || !info.dli_fname) Fail("cannot identify the starting module");
    const auto name = std::filesystem::path(info.dli_fname).filename().string();
    char line[160];
    std::snprintf(line, sizeof(line), "start=%s args=%016zx argp=%016zx\n", name.c_str(), startArgs,
                  static_cast<std::size_t>(reinterpret_cast<std::uintptr_t>(startArgp)));
    Write(line);
    if (name != reenterFrom) return;
    Load(reenterPath, 0, nullptr);
    if (reenterFromThread) std::thread([] { Load(reenterPath, 0, nullptr); }).join();
}

int main(int argc, char** argv) {
    if (argc < 4) Fail("usage: <args> <argp> [--reenter|--reenter-and-thread <module> <path>] <module>...");
    const auto args = static_cast<std::size_t>(std::strtoull(argv[1], nullptr, 0));
    const auto* argp = reinterpret_cast<const void*>(static_cast<std::uintptr_t>(std::strtoull(argv[2], nullptr, 0)));
    int first = 3;
    if (std::string_view(argv[3]) == "--reenter" || std::string_view(argv[3]) == "--reenter-and-thread") {
        reenterFromThread = std::string_view(argv[3]) == "--reenter-and-thread";
        if (argc < 7) Fail("--reenter needs a module name, a path and a module to load");
        reenterFrom = argv[4];
        reenterPath = argv[5];
        first = 6;
    }
    for (int index = first; index < argc; ++index) Load(argv[index], args, argp);
    return 0;
}
