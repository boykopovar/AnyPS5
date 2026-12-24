#include "../relinker/tests/ElfFixture.hpp"
#include <io/NativePath.hpp>
#include <relinker/pipeline/Conversion.hpp>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <string_view>
#include <utility>
#include <vector>

namespace {

class SilentProgress final : public Domain::IProgress {
public:
    void Report(const Domain::ProgressEvent&) override {}
    void Message(std::string_view) override {}
};

}

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    if (size < 1) return 0;
    const std::uint8_t selector = data[0];
    static const std::vector<std::uint8_t> code = {0xC3};
    static const std::vector<std::uint8_t> executable = RelinkerTests::MakeExecutable(code);
    Relinker::ConversionInput input;
    input.InputPath = Io::NativePath("/input/eboot.bin");
    input.OutputPath = Io::NativePath("/output/eboot");
    input.ModuleRoot = "/input";
    input.Executable = executable;
    input.Modules.push_back({Io::NativePath("/input/sce_module/fuzzed.prx"), std::vector<std::uint8_t>(data + 1, data + size), {}});
    Relinker::ConversionOptions options;
    switch (selector % 3) {
    case 0: options.Target = Relinker::TargetSystem::Linux; break;
    case 1: options.Target = Relinker::TargetSystem::Windows; break;
    default: options.Target = Relinker::TargetSystem::MacOs; break;
    }
    options.ToIntel = (selector & 0x04) != 0;
    options.FunctionSymbolRoots = (selector & 0x08) != 0;
    options.TrapSdkSyscallStubs = (selector & 0x10) != 0;
    SilentProgress progress;
    try {
        Relinker::Conversion(progress).Convert(std::move(input), options);
    } catch (const std::exception&) {
    }
    return 0;
}
