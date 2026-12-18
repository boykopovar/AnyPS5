#include "TestProgress.hpp"
#include <relinker/pipeline/Conversion.hpp>
#include <relinker/guest/GuestImage.hpp>
#include <relinker/analysis/SyscallScanner.hpp>
#include <relinker/analysis/CodeInstructionCollector.hpp>
#include <io/BufferUtils.hpp>
#include <io/NativePath.hpp>
#include <codegen/IAmd64OnlyConverter.hpp>
#include <codegen/CodegenException.hpp>
#include <elfpatcher/windows/WindowsRelocationBuilder.hpp>
#include <algorithm>
#include <array>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

template<typename TAction>
void reject(TAction action) {
    try { action(); } catch (const Domain::RelinkerException&) { return; }
    throw std::runtime_error("Invalid conversion was accepted");
}

std::vector<std::uint8_t> fixture(const std::string& needed = {}, const std::string& soname = {}, const std::string& moduleName = {}) {
    std::vector<std::uint8_t> bytes(0x3000);
    const std::array<std::uint8_t, 7> magic{0x7f, 'E', 'L', 'F', 2, 1, 1};
    std::copy(magic.begin(), magic.end(), bytes.begin());
    Io::WriteU16(bytes, 16, 3);
    Io::WriteU16(bytes, 18, 62);
    Io::WriteU32(bytes, 20, 1);
    Io::WriteU64(bytes, 24, 0x1000);
    Io::WriteU64(bytes, 32, 64);
    Io::WriteU16(bytes, 52, 64);
    Io::WriteU16(bytes, 54, 56);
    Io::WriteU16(bytes, 56, 8);
    Io::WriteU16(bytes, 58, 64);
    const auto header = [&](std::size_t index, unsigned type, unsigned flags, unsigned offset, unsigned size) {
        const auto at = 64 + index * 56;
        Io::WriteU32(bytes, at, type);
        Io::WriteU32(bytes, at + 4, flags);
        Io::WriteU64(bytes, at + 8, offset);
        Io::WriteU64(bytes, at + 16, offset);
        Io::WriteU64(bytes, at + 24, offset);
        Io::WriteU64(bytes, at + 32, size);
        Io::WriteU64(bytes, at + 40, size);
        Io::WriteU64(bytes, at + 48, 8);
    };
    header(0, 1, 5, 0x1000, 8);
    header(1, 1, 6, 0x2000, 0x1000);
    for (std::size_t index = 3; index < 8; ++index) header(index, 0x6fffff01, 0, 0, 0);
    bytes[0x1000] = 0xc3;
    const std::size_t sonameOffset = needed.empty() ? 1 : needed.size() + 2;
    const std::size_t moduleNameOffset = soname.empty() ? sonameOffset : sonameOffset + soname.size() + 1;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> tags{{5, 0x2600}, {10, moduleName.empty() ? moduleNameOffset : moduleNameOffset + moduleName.size() + 1}, {6, 0x2620}, {11, 24}, {7, 0x2700}, {8, 0}, {9, 24}, {4, 0x2680}};
    if (!needed.empty()) {
        std::copy(needed.begin(), needed.end(), bytes.begin() + 0x2601);
        tags.push_back({1, 1});
    }
    if (!soname.empty()) {
        std::copy(soname.begin(), soname.end(), bytes.begin() + 0x2600 + static_cast<std::ptrdiff_t>(sonameOffset));
        tags.push_back({14, sonameOffset});
    }
    if (!moduleName.empty()) {
        std::copy(moduleName.begin(), moduleName.end(), bytes.begin() + 0x2600 + static_cast<std::ptrdiff_t>(moduleNameOffset));
        tags.push_back({0x6100000d, (std::uint64_t{1} << 48) | moduleNameOffset});
    }
    tags.push_back({0, 0});
    header(2, 2, 6, 0x2000, tags.size() * 16);
    for (std::size_t index = 0; index < tags.size(); ++index) {
        Io::WriteU64(bytes, 0x2000 + index * 16, tags[index].first);
        Io::WriteU64(bytes, 0x2008 + index * 16, tags[index].second);
    }
    Io::WriteU32(bytes, 0x2680, 1);
    Io::WriteU32(bytes, 0x2684, 1);
    return bytes;
}

Relinker::ConversionInput input() {
    Relinker::ConversionInput result;
    result.Executable = fixture();
    result.InputPath = "virtual/title/custom-name.bin";
    result.OutputPath = "virtual/output/title";
    result.ModuleRoot = "virtual/title";
    return result;
}

void convert() {
    TestProgress progress;
    const Relinker::Conversion converter(progress);
    for (const auto target : {Relinker::TargetSystem::Windows, Relinker::TargetSystem::Linux}) {
        Relinker::ConversionOptions options;
        options.Target = target;
        options.ToIntel = true;
        auto source = input();
        source.Modules.push_back({"virtual/title/sce_module/plugin.prx", fixture()});
        const auto output = converter.Convert(std::move(source), options);
        require(output.Executable.size() > 64, "No executable returned");
        require(output.Executable.front() == (target == Relinker::TargetSystem::Windows ? 'M' : 0x7f), "Wrong target format");
        require(output.Modules.size() == 1, "Module was not converted");
        require(output.Modules.front().Path.generic_string() == "virtual/output/app0/sce_module/plugin.prx.guest.prx", "Wrong module layout");
        require(output.Modules.front().Bytes.front() == output.Executable.front(), "Wrong module format");
        require(progress.Events.back().Stage == Domain::ProgressStage::Executable && progress.Events.back().Completed == 1, "Conversion did not finish");
        for (const auto& event : progress.Events) require(event.Completed <= event.Total, "Invalid counters");
        if (target == Relinker::TargetSystem::Windows) {
            std::uint64_t previous = 0;
            bool intermediate = false;
            for (const auto& event : progress.Events) {
                if (event.Stage != Domain::ProgressStage::Image) continue;
                require(event.Input == "virtual/title/custom-name.bin", "Lost image input identity");
                require(event.Total == 10000 && event.Completed >= previous, "Image progress moved backwards");
                intermediate |= event.Completed > 0 && event.Completed < event.Total;
                previous = event.Completed;
            }
            require(intermediate && previous == 10000, "Missing image progress");
        }
        progress.Events.clear();
    }
    auto source = input();
    source.Modules.push_back({"virtual/escaped.prx", fixture()});
    reject([&] { converter.Convert(source, {}); });
    source = input();
    source.Modules.push_back({"virtual/title/sce_module/plugin.prx", fixture()});
    source.Modules.push_back(source.Modules.front());
    reject([&] { converter.Convert(source, {}); });
    source = input();
    source.Icon = std::vector<std::uint8_t>{};
    Relinker::ConversionOptions windows;
    windows.Target = Relinker::TargetSystem::Windows;
    reject([&] { converter.Convert(source, windows); });
    source = input();
    source.Executable = {};
    reject([&] { converter.Convert(source, {}); });
    require(progress.Events.back().Completed != 1 || progress.Events.back().Stage != Domain::ProgressStage::Executable, "Failed conversion reported completion");
}

void backupCopies() {
    for (const auto target : {Relinker::TargetSystem::Windows, Relinker::TargetSystem::Linux}) {
        TestProgress progress;
        Relinker::ConversionOptions options;
        options.Target = target;
        auto source = input();
        for (const auto* name : {"libSceFace.prx", "libSceFace.prx.esbak", "libSceFace.prxbak"})
            source.Modules.push_back({std::filesystem::path("virtual/title/sce_module") / name, fixture({}, "libSceFace.prx")});
        const auto output = Relinker::Conversion(progress).Convert(std::move(source), options);
        require(output.Modules.size() == 1 && output.Modules.front().Path.generic_string() == "virtual/output/app0/sce_module/libSceFace.prx.guest.prx", "A backup copy was converted");
        for (const auto* name : {"libSceFace.prx.esbak", "libSceFace.prxbak"})
            require(progress.Messages.find(std::string("Skipping backup copy: sce_module/") + name + " (same SONAME as sce_module/libSceFace.prx)\n") != std::string::npos, "A skipped backup copy was not reported");
    }
    TestProgress progress;
    auto source = input();
    source.Modules.push_back({"virtual/title/sce_module/libSceFace.prx", fixture({}, "libSceFace.prx")});
    source.Modules.push_back({"virtual/title/sce_module/libSceFace.prx.esbak", fixture({}, "libSceFaceOld.prx")});
    const auto output = Relinker::Conversion(progress).Convert(std::move(source), {});
    require(output.Modules.size() == 2 && progress.Messages.find("Skipping backup copy") == std::string::npos, "A module with another SONAME was skipped as a backup copy");
    for (const auto target : {Relinker::TargetSystem::Windows, Relinker::TargetSystem::Linux}) {
        TestProgress unnamed;
        Relinker::ConversionOptions options;
        options.Target = target;
        auto modules = input();
        modules.Modules.push_back({"virtual/title/sce_module/libSceJobManager.prx", fixture({}, {}, "libSceJobManager")});
        modules.Modules.push_back({"virtual/title/sce_module/libSceJobManager.prx.esbak", fixture({}, {}, "libSceJobManager")});
        const auto converted = Relinker::Conversion(unnamed).Convert(std::move(modules), options);
        require(converted.Modules.size() == 1 && converted.Modules.front().Path.generic_string() == "virtual/output/app0/sce_module/libSceJobManager.prx.guest.prx", "A backup copy without a SONAME was converted");
        require(unnamed.Messages.find("Skipping backup copy: sce_module/libSceJobManager.prx.esbak (same module names as sce_module/libSceJobManager.prx)\n") != std::string::npos, "A skipped backup copy without a SONAME was not reported");
    }
    TestProgress other;
    auto modules = input();
    modules.Modules.push_back({"virtual/title/sce_module/libSceJobManager.prx", fixture({}, {}, "libSceJobManager")});
    modules.Modules.push_back({"virtual/title/sce_module/libSceJobManager.prx.esbak", fixture({}, {}, "libSceJobManagerOld")});
    modules.Modules.push_back({"virtual/title/sce_module/plugin.prx", fixture()});
    modules.Modules.push_back({"virtual/title/sce_module/plugin.prx.esbak", fixture()});
    const auto kept = Relinker::Conversion(other).Convert(std::move(modules), {});
    require(kept.Modules.size() == 4 && other.Messages.find("Skipping backup copy") == std::string::npos, "A module without a SONAME was skipped as a backup copy of a module with other or no module names");
}

void runtimeLifecyclePolicy() {
    TestProgress progress;
    const Relinker::Conversion converter(progress);
    for (const auto* directory : {"sce_module", "sce_modules", "prx", "Media/Plugins"}) {
        auto source = input();
        const auto parent = source.ModuleRoot / directory;
        auto module = fixture();
        Io::WriteU64(module, 0x2080, 12);
        Io::WriteU64(module, 0x2088, 0x1000);
        Io::WriteU64(module, 208, 160);
        Io::WriteU64(module, 216, 160);
        source.Modules.push_back({parent / "plugin.prx", std::move(module)});
        source.RuntimeDirectories.push_back(parent);
        const auto output = converter.Convert(std::move(source), {});
        const auto& bytes = output.Modules.at(0).Bytes;
        const auto headers = Io::ReadU64(bytes, 32);
        bool initializesOnMapping = false;
        for (std::uint16_t index = 0; index < Io::ReadU16(bytes, 56); ++index) {
            const auto header = headers + index * 56;
            if (Io::ReadU32(bytes, header) != 2) continue;
            const auto dynamic = Io::ReadU64(bytes, header + 8);
            const auto end = dynamic + Io::ReadU64(bytes, header + 32);
            for (auto offset = dynamic; offset < end; offset += 16)
                if (Io::ReadU64(bytes, offset) == 12) initializesOnMapping = Io::ReadU64(bytes, offset + 8) != 0;
        }
        require(initializesOnMapping == (std::string_view(directory) != "Media/Plugins"), "Default SDK directories lost their mapping initializer");
    }
}

void fixedBase() {
    TestProgress progress;
    const Relinker::Conversion converter(progress);
    auto source = input();
    source.Modules.push_back({"virtual/title/sce_module/plugin.prx", fixture()});
    const auto standard = converter.Convert(source, {});
    Relinker::ConversionOptions lazy;
    lazy.LazyBinding = true;
    const auto independent = converter.Convert(input(), lazy);
    Relinker::ConversionOptions options;
    options.LinuxFixedBase = 0x400000000;
    const auto fixed = converter.Convert(source, options);
    require(Io::ReadU16(standard.Executable, 16) == 2 && Io::ReadU16(fixed.Executable, 16) == 2, "Fixed base did not select ET_EXEC");
    require(Io::ReadU16(independent.Executable, 16) == 3, "Lazy binding did not keep ET_DYN");
    require(standard.LinuxBase == 0x400000 && fixed.LinuxBase == *options.LinuxFixedBase && !independent.LinuxBase, "Conversion reported the wrong Linux base");
    require(Io::ReadU64(fixed.Executable, 24) == Io::ReadU64(standard.Executable, 24) + *options.LinuxFixedBase - 0x400000, "Fixed entry was not rebased above 4 GiB");
    require(fixed.Modules.front().Bytes == standard.Modules.front().Bytes, "Executable fixed base changed a bundled module");
    for (const auto target : {Relinker::TargetSystem::Windows, Relinker::TargetSystem::MacOs}) {
        Relinker::ConversionOptions other;
        other.Target = target;
        require(!converter.Convert(source, other).LinuxBase, "A non-Linux conversion reported a Linux base");
        options.Target = target;
        reject([&] { converter.Convert(source, options); });
    }
}

void scanning() {
    TestProgress progress;
    const auto scanner = Relinker::MakeSyscallScanner(progress);
    std::vector<std::uint8_t> code(150000, 0x90);
    require(scanner->ScanCodeSectionForSyscalls(code, 0, code.size(), "sample.prx").empty(), "Unexpected syscall trap");
    require(std::any_of(progress.Events.begin(), progress.Events.end(), [](const auto& event) { return event.Completed > 0 && event.Completed < event.Total; }), "Only start and finish were reported");
    for (const auto& event : progress.Events) require(event.Input == "sample.prx", "Lost scanner input identity");
    progress.Events.clear();
    Domain::ProgramHeader header{};
    header.Type = 1;
    header.Flags = 1;
    header.FileSize = code.size();
    header.MemorySize = code.size();
    const auto converter = Codegen::MakeAmd64OnlyConverter(Codegen::Amd64OnlyTarget::Intel, [&](auto completed, auto total) { progress.Report({Domain::ProgressStage::Lowering, "sample.prx", completed, total}); });
    require(converter->Convert(code, {header}).Bytes == code, "Progress changed instruction conversion");
    std::uint64_t previous = 0;
    for (const auto& event : progress.Events) {
        require(event.Completed >= previous && event.Completed <= event.Total, "Instruction conversion progress moved backwards");
        previous = event.Completed;
    }
    require(previous == progress.Events.back().Total, "Instruction conversion progress did not finish");
    reject([&] { scanner->ScanCodeSectionForSyscalls(code, 0, (std::uint64_t{1} << 32) + code.size()); });
    auto image = code;
    image.resize(code.size() + 64, 0x90);
    image.back() = 0xc3;
    Io::WriteU64(image, 24, 64);
    header.Offset = 64;
    header.MappedAddress = 64;
    previous = 0;
    std::size_t updates = 0;
    const auto instructions = Relinker::CodeInstructionCollector().Collect(image, {header}, [&](auto completed, auto total) {
        require(completed >= previous && completed <= total, "Image analysis progress moved backwards");
        previous = completed;
        ++updates;
    });
    require(instructions.size() == code.size(), "Progress changed image code analysis");
    require(updates > 10 && previous == 10000, "Missing intermediate image analysis progress");
    std::vector<std::uint8_t> wrappingImage(0x1000);
    Io::WriteU64(wrappingImage, 24, 0x2000);
    wrappingImage[0x200] = 0xc3;
    wrappingImage[0x208] = 0xc3;
    Io::WriteU64(wrappingImage, 0x3c0, 0x2008);
    Io::WriteU64(wrappingImage, 0x700, 0x2008);
    Domain::ProgramHeader execHeader{};
    execHeader.Type = 1;
    execHeader.Flags = 1;
    execHeader.Offset = 0x200;
    execHeader.MappedAddress = 0x2000;
    execHeader.FileSize = 0x100;
    execHeader.MemorySize = 0x100;
    Domain::ProgramHeader dynamicHeader{};
    dynamicHeader.Type = 2;
    dynamicHeader.Flags = 6;
    dynamicHeader.Offset = 0x100;
    dynamicHeader.MappedAddress = 0x1000;
    dynamicHeader.FileSize = 48;
    dynamicHeader.MemorySize = 48;
    Domain::ProgramHeader wrappingDataHeader{};
    wrappingDataHeader.Type = 1;
    wrappingDataHeader.Flags = 0;
    wrappingDataHeader.Offset = ~std::uint64_t{0} - 63;
    wrappingDataHeader.MappedAddress = 0x8000;
    wrappingDataHeader.FileSize = 0x410;
    wrappingDataHeader.MemorySize = 0x410;
    auto controlDataHeader = wrappingDataHeader;
    controlDataHeader.Offset = 0x300;
    for (const auto [addrTag, sizeTag] : {std::pair{25u, 27u}, std::pair{26u, 28u}, std::pair{32u, 33u}}) {
        Io::WriteU64(wrappingImage, 0x100, addrTag);
        Io::WriteU64(wrappingImage, 0x108, 0x8400);
        Io::WriteU64(wrappingImage, 0x110, sizeTag);
        Io::WriteU64(wrappingImage, 0x118, 8);
        Io::WriteU64(wrappingImage, 0x120, 0);
        Io::WriteU64(wrappingImage, 0x128, 0);
        reject([&] { Relinker::CodeInstructionCollector().Collect(wrappingImage, {execHeader, dynamicHeader, wrappingDataHeader}); });
        const auto roots = Relinker::CodeInstructionCollector().Collect(wrappingImage, {execHeader, dynamicHeader, controlDataHeader});
        require(roots == std::vector<Domain::VirtualAddress>{0x2000, 0x2008}, "Valid initializer array roots were not collected");
        Io::WriteU64(wrappingImage, 0x3c0, 0);
        reject([&] { Relinker::CodeInstructionCollector().Collect(wrappingImage, {execHeader, dynamicHeader, wrappingDataHeader}); });
        Io::WriteU64(wrappingImage, 0x3c0, 0x2008);
    }
    code[70000] = 0x0f;
    code[70001] = 0x05;
    progress.Events.clear();
    reject([&] { scanner->ScanCodeSectionForSyscalls(code, 0, code.size()); });
    require(progress.Events.back().Completed < progress.Events.back().Total, "Failed scan reported completion");
}

void branchAcrossSignedBoundary() {
    std::vector<std::uint8_t> image(64 + 32, 0x90);
    image[64] = 0xc3;
    const std::array<std::uint8_t, 5> jump{0xe9, 0xeb, 0xff, 0xff, 0xff};
    std::copy(jump.begin(), jump.end(), image.begin() + 64 + 16);
    image.back() = 0xc3;
    Domain::ProgramHeader header{};
    header.Type = 1;
    header.Flags = 1;
    header.Offset = 64;
    header.MappedAddress = 0x7ffffffffffffff0;
    header.FileSize = image.size() - 64;
    header.MemorySize = header.FileSize;
    Io::WriteU64(image, 24, 0x8000000000000000);
    const auto instructions = Relinker::CodeInstructionCollector().Collect(image, {header});
    require(std::binary_search(instructions.begin(), instructions.end(), 0x8000000000000000ull), "Lost the entry above the signed boundary");
    require(std::binary_search(instructions.begin(), instructions.end(), 0x7ffffffffffffff0ull), "Lost the branch target below the signed boundary");
}

void fsAccessAfterShortAmdOnlySite() {
    TestProgress progress;
    const Relinker::Conversion converter(progress);
    const std::array<std::uint8_t, 14> code{0xc5, 0xf8, 0x53, 0xe2, 0x64, 0x48, 0x8b, 0x04, 0x25, 0x00, 0x00, 0x00, 0x00, 0xc3};
    for (const auto target : {Relinker::TargetSystem::Windows, Relinker::TargetSystem::Linux}) {
        Relinker::ConversionOptions options;
        options.Target = target;
        options.ToIntel = true;
        auto source = input();
        std::copy(code.begin(), code.end(), source.Executable.begin() + 0x1000);
        Io::WriteU64(source.Executable, 64 + 32, code.size());
        Io::WriteU64(source.Executable, 64 + 40, code.size());
        const std::size_t tls = 64 + 3 * 56;
        Io::WriteU32(source.Executable, tls, 7);
        Io::WriteU32(source.Executable, tls + 4, 4);
        for (const std::size_t field : {8u, 16u, 24u}) Io::WriteU64(source.Executable, tls + field, 0x2800);
        Io::WriteU64(source.Executable, tls + 32, 0);
        Io::WriteU64(source.Executable, tls + 40, 0x10);
        Io::WriteU64(source.Executable, tls + 48, 0x10);
        const auto output = converter.Convert(std::move(source), options);
        require(output.Executable.front() == (target == Relinker::TargetSystem::Windows ? 'M' : 0x7f), "An FS access after a short AMD-only instruction did not convert");
    }
}

void fsAccessAfterLongZeroPadding() {
    constexpr std::uint64_t base = 0x1000;
    const std::array<std::uint8_t, 9> fsRead{0x64, 0x48, 0x8b, 0x04, 0x25, 0x00, 0x00, 0x00, 0x00};
    const auto collect = [&](std::size_t padding) {
        std::vector<std::uint8_t> image(64 + 0x80, 0xcc);
        const std::size_t entry = 64 + 0x10;
        image[entry] = 0xc3;
        std::fill_n(image.begin() + static_cast<std::ptrdiff_t>(entry + 1), padding, std::uint8_t{0});
        const auto function = entry + 1 + padding;
        std::copy(fsRead.begin(), fsRead.end(), image.begin() + static_cast<std::ptrdiff_t>(function));
        image[function + fsRead.size()] = 0xc3;
        Io::WriteU64(image, 24, base + 0x10);
        Domain::ProgramHeader header{};
        header.Type = 1;
        header.Flags = 1;
        header.Offset = 64;
        header.MappedAddress = base;
        header.FileSize = image.size() - 64;
        header.MemorySize = header.FileSize;
        const auto instructions = Relinker::CodeInstructionCollector().Collect(image, {header});
        return std::binary_search(instructions.begin(), instructions.end(), base + (function - 64));
    };
    require(collect(15), "Lost an FS access after zero padding up to the next 16-byte boundary");
    require(collect(31), "Lost an FS access after zero padding that crosses a 16-byte boundary");
    require(collect(47), "Lost an FS access after zero padding that crosses two 16-byte boundaries");
    require(!collect(79), "Took a zero run longer than function padding for padding");
}

class FailingProgress final : public Domain::IProgress {
public:
    std::string InputPath;
    void Report(const Domain::ProgressEvent&) override {
        Domain::RelinkerException error("diagnostic context", 0x1234);
        error.InputPath = InputPath;
        throw error;
    }
    void Message(std::string_view) override {}
};

void diagnosticContext() {
    for (const bool specific : {false, true}) {
        FailingProgress progress;
        if (specific) progress.InputPath = "virtual/title/sce_module/plugin.prx";
        const auto source = input();
        try { Relinker::Conversion(progress).Convert(source, {}); }
        catch (const Domain::RelinkerException& error) {
            require(error.InputPath == (specific ? progress.InputPath : Io::Utf8Path(source.InputPath)), "Wrong diagnostic input path");
            require(error.FailureOffset == 0x1234, "Diagnostic offset changed");
            require(std::string(error.what()) == "diagnostic context", "Diagnostic message changed");
            continue;
        }
        throw std::runtime_error("Diagnostic failure was swallowed");
    }
}

class CancellingProgress final : public Domain::IProgress {
public:
    Domain::ProgressStage Stage = Domain::ProgressStage::Decode;
    void Report(const Domain::ProgressEvent& event) override {
        if (event.Stage == Stage && event.Completed > 0) throw std::runtime_error("cancelled");
    }
    void Message(std::string_view) override {}
};

void cancellation() {
    for (const auto stage : {Domain::ProgressStage::Decode, Domain::ProgressStage::Image}) {
        CancellingProgress progress;
        progress.Stage = stage;
        Relinker::ConversionOptions options;
        options.Target = Relinker::TargetSystem::Windows;
        try { Relinker::Conversion(progress).Convert(input(), options); }
        catch (const std::runtime_error& error) {
            require(std::string(error.what()) == "cancelled", "Callback exception was replaced");
            continue;
        }
        throw std::runtime_error("Callback exception was swallowed");
    }
}

void baseRelocations() {
    Elfpatcher::Windows::WindowsRelocationBuilder builder;
    const auto relocs = builder.BuildBaseRelocations({0x10000, 0x10000, 0x10008});
    require(relocs.size() == 12, "Base relocation duplicates were not deduplicated");
    require(Io::ReadU32(relocs, 0) == 0x10000, "Wrong base relocation page RVA");
    require(Io::ReadU32(relocs, 4) == 12, "Wrong base relocation block size");
    require(Io::ReadU16(relocs, 8) == 0xa000, "Wrong first relocation entry");
    require(Io::ReadU16(relocs, 10) == 0xa008, "Wrong second relocation entry");
    const auto spanning = builder.BuildBaseRelocations({0x10ffc, 0x10fff});
    require(spanning.size() == 12 && Io::ReadU32(spanning, 0) == 0x10000, "A page-spanning base relocation was not placed in its first page");
    require(Io::ReadU16(spanning, 8) == 0xaffc && Io::ReadU16(spanning, 10) == 0xafff, "Wrong page-spanning base relocation entries");
}

std::size_t fileOffset(const std::vector<std::uint8_t>& pe, std::uint32_t address) {
    const auto header = Io::ReadU32(pe, 0x3c);
    const auto sections = header + 24 + Io::ReadU16(pe, header + 20);
    for (std::size_t index = 0; index < Io::ReadU16(pe, header + 6); ++index) {
        const auto at = sections + index * 40;
        const auto start = Io::ReadU32(pe, at + 12);
        if (address >= start && address - start < Io::ReadU32(pe, at + 16)) return Io::ReadU32(pe, at + 20) + address - start;
    }
    throw std::runtime_error("Unmapped PE address");
}

bool exports(const std::vector<std::uint8_t>& pe, std::string_view name) {
    const auto address = Io::ReadU32(pe, Io::ReadU32(pe, 0x3c) + 24 + 112);
    if (address == 0) return false;
    const auto directory = fileOffset(pe, address);
    const auto names = fileOffset(pe, Io::ReadU32(pe, directory + 32));
    for (std::size_t index = 0; index < Io::ReadU32(pe, directory + 24); ++index) {
        if (reinterpret_cast<const char*>(pe.data() + fileOffset(pe, Io::ReadU32(pe, names + index * 4))) == name) return true;
    }
    return false;
}

bool zeroFilled(const std::vector<std::uint8_t>& pe, std::uint32_t address) {
    const auto header = Io::ReadU32(pe, 0x3c);
    const auto sections = header + 24 + Io::ReadU16(pe, header + 20);
    for (std::size_t index = 0; index < Io::ReadU16(pe, header + 6); ++index) {
        const auto at = sections + index * 40;
        const auto start = Io::ReadU32(pe, at + 12);
        if (address >= start && address - start < std::max(Io::ReadU32(pe, at + 8), Io::ReadU32(pe, at + 16))) return Io::ReadU32(pe, at + 16) == 0;
    }
    throw std::runtime_error("Unmapped PE address");
}

std::vector<std::string> deferredNames(const std::vector<std::uint8_t>& pe, std::uint32_t wanted) {
    const auto directory = fileOffset(pe, Io::ReadU32(pe, Io::ReadU32(pe, 0x3c) + 24 + 112));
    const auto names = fileOffset(pe, Io::ReadU32(pe, directory + 32));
    const auto ordinals = fileOffset(pe, Io::ReadU32(pe, directory + 36));
    const auto functions = fileOffset(pe, Io::ReadU32(pe, directory + 28));
    for (std::size_t index = 0; index < Io::ReadU32(pe, directory + 24); ++index) {
        if (std::string_view(reinterpret_cast<const char*>(pe.data() + fileOffset(pe, Io::ReadU32(pe, names + index * 4)))) != Relinker::GuestInitializeExport) continue;
        const auto address = Io::ReadU32(pe, functions + Io::ReadU16(pe, ordinals + index * 2) * 4);
        std::vector<std::string> result;
        if (zeroFilled(pe, address)) return result;
        const auto table = fileOffset(pe, address);
        auto position = table + 8 + static_cast<std::size_t>(Io::ReadU32(pe, table + 4)) * 4;
        for (int block = 0; block < 2; ++block) {
            const auto magic = Io::ReadU32(pe, position);
            if (magic != Relinker::GuestDeferredDependenciesMagic && magic != Relinker::GuestDeferredSweepMagic) break;
            const auto count = Io::ReadU32(pe, position + 4);
            position += 8;
            for (std::uint32_t listed = 0; listed < count; ++listed) {
                const std::string name(reinterpret_cast<const char*>(pe.data() + position));
                if (magic == wanted) result.push_back(name);
                position += name.size() + 1;
            }
        }
        return result;
    }
    throw std::runtime_error("No deferred initialization table");
}

std::vector<std::string> deferredDependencies(const std::vector<std::uint8_t>& pe) { return deferredNames(pe, Relinker::GuestDeferredDependenciesMagic); }

std::vector<std::string> deferredSweep(const std::vector<std::uint8_t>& pe) { return deferredNames(pe, Relinker::GuestDeferredSweepMagic); }

void runtimeDirectories() {
    TestProgress progress;
    const Relinker::Conversion converter(progress);
    Relinker::ConversionOptions options;
    options.Target = Relinker::TargetSystem::Windows;
    for (const auto* directory : {"sce_module", "sce_modules", "prx", "Media/Modules"}) {
        auto source = input();
        const auto parent = source.ModuleRoot / directory;
        source.Executable = fixture("needed.prx");
        source.Modules.push_back({parent / "needed.prx", fixture()});
        source.RuntimeDirectories.push_back(parent);
        const auto output = converter.Convert(std::move(source), options);
        require(output.Modules.size() == 1, "Module was not converted");
        require(exports(output.Modules.front().Bytes, Relinker::GuestInitializeExport) == (std::string_view(directory) == "Media/Modules"), "Wrong start of a runtime module the executable needs");
    }
    for (const auto* directory : {"sce_module", "sce_modules", "prx", "Media/Modules"}) {
        auto source = input();
        const auto parent = source.ModuleRoot / directory;
        const auto plugins = source.ModuleRoot / "Media/Plugins";
        source.Modules.push_back({plugins / "plugin.prx", fixture("needed.prx")});
        source.Modules.push_back({parent / "needed.prx", fixture()});
        source.RuntimeDirectories.push_back(plugins);
        source.RuntimeDirectories.push_back(parent);
        const auto output = converter.Convert(std::move(source), options);
        require(output.Modules.size() == 2, "Modules were not converted");
        for (const auto& module : output.Modules) {
            const bool plugin = module.SourcePath.filename() == "plugin.prx";
            require(exports(module.Bytes, Relinker::GuestInitializeExport) == (plugin || std::string_view(directory) == "Media/Modules"), "Wrong start of a runtime module another runtime module needs");
            if (plugin) {
                const auto listed = deferredDependencies(module.Bytes);
                require(listed == (std::string_view(directory) == "Media/Modules" ? std::vector<std::string>{"needed.prx.guest.prx"} : std::vector<std::string>{}), "Wrong deferred dependencies of a plugin");
            } else if (exports(module.Bytes, Relinker::GuestInitializeExport)) require(deferredDependencies(module.Bytes).empty(), "A module without dependencies lists some");
        }
    }
    {
        auto source = input();
        const auto plugins = source.ModuleRoot / "Media/Plugins";
        source.Modules.push_back({plugins / "core.prx", fixture("common.prx")});
        source.Modules.push_back({plugins / "common.prx", fixture()});
        source.Modules.push_back({plugins / "other.prx", fixture()});
        source.RuntimeDirectories.push_back(plugins);
        const auto output = converter.Convert(std::move(source), options);
        require(output.Modules.size() == 3, "Modules were not converted");
        for (const auto& module : output.Modules) {
            const auto name = module.SourcePath.filename().string();
            require(exports(module.Bytes, Relinker::GuestInitializeExport), "A plugin was not deferred");
            require(deferredSweep(module.Bytes) == std::vector<std::string>{"common.prx.guest.prx"}, ("Wrong sweep list of " + name).c_str());
            require(deferredDependencies(module.Bytes) == (name == "core.prx" ? std::vector<std::string>{"common.prx.guest.prx"} : std::vector<std::string>{}), ("Wrong dependencies of " + name).c_str());
        }
    }
}

void relocationValidation() {
    TestProgress progress;
    const Relinker::Conversion converter(progress);
    {
        auto source = input();
        Io::WriteU64(source.Executable, 0x2058, 24);
        Io::WriteU64(source.Executable, 0x2700, 0x2000);
        Io::WriteU64(source.Executable, 0x2708, (static_cast<std::uint64_t>(0x9999) << 32) | 0x99);
        Io::WriteU64(source.Executable, 0x2710, 0);
        try {
            converter.Convert(source, {});
            throw std::runtime_error("Unsupported relocation type was accepted");
        } catch (const Domain::RelinkerException& error) {
            require(std::string(error.what()) == "Unsupported relocation type 0x99", "Wrong error for unsupported relocation");
            require(error.FailureOffset == 0x2700, "Wrong failure offset for unsupported relocation");
        }
    }
    {
        auto source = input();
        const std::vector<std::pair<std::uint64_t, std::uint64_t>> tags{
            {5, 0x2600}, {10, 1}, {6, 0x2620}, {11, 24}, {7, 0x2700}, {8, 0}, {9, 24}, {4, 0x2680},
            {3, 0x2000}, {20, 7}, {23, 0x2780}, {2, 24}, {0, 0}
        };
        const auto at = 64 + 2 * 56;
        Io::WriteU64(source.Executable, at + 32, tags.size() * 16);
        Io::WriteU64(source.Executable, at + 40, tags.size() * 16);
        for (std::size_t index = 0; index < tags.size(); ++index) {
            Io::WriteU64(source.Executable, 0x2000 + index * 16, tags[index].first);
            Io::WriteU64(source.Executable, 0x2008 + index * 16, tags[index].second);
        }
        Io::WriteU64(source.Executable, 0x2780, 0x2000);
        Io::WriteU64(source.Executable, 0x2788, (static_cast<std::uint64_t>(1) << 32) | 8);
        Io::WriteU64(source.Executable, 0x2790, 0);
        try {
            converter.Convert(source, {});
            throw std::runtime_error("Unsupported PLT relocation type was accepted");
        } catch (const Domain::RelinkerException& error) {
            require(std::string(error.what()) == "Unsupported PLT relocation type", "Wrong error for unsupported PLT relocation");
            require(error.FailureOffset == 0x2780, "Wrong failure offset for unsupported PLT relocation");
        }
    }
}

}

void sysvHashBoundsInCodeInstructionCollector() {
    auto baseImage = fixture();
    const auto parseHeaders = [](const std::vector<std::uint8_t>& bytes) {
        std::vector<Domain::ProgramHeader> headers;
        const auto count = Io::ReadU16(bytes, 56);
        for (std::size_t i = 0; i < count; ++i) {
            const auto at = 64 + i * 56;
            Domain::ProgramHeader h{};
            h.Type = Io::ReadU32(bytes, at);
            h.Flags = Io::ReadU32(bytes, at + 4);
            h.Offset = Io::ReadU64(bytes, at + 8);
            h.MappedAddress = Io::ReadU64(bytes, at + 16);
            h.FileSize = Io::ReadU64(bytes, at + 32);
            h.MemorySize = Io::ReadU64(bytes, at + 40);
            headers.push_back(h);
        }
        return headers;
    };
    const auto headers = parseHeaders(baseImage);
    const auto checkRejection = [&](const std::vector<std::uint8_t>& img, std::string_view expected) {
        try {
            Relinker::CodeInstructionCollector().Collect(img, headers);
            throw std::runtime_error("Collector accepted invalid SysV hash table");
        } catch (const Domain::RelinkerException& error) {
            require(std::string(error.what()).find(expected) != std::string::npos, "Wrong error message from collector");
        }
    };
    {
        auto zeroBucket = baseImage;
        Io::WriteU32(zeroBucket, 0x2680, 0);
        checkRejection(zeroBucket, "invalid SysV hash header");
    }
    {
        auto zeroChain = baseImage;
        Io::WriteU32(zeroChain, 0x2684, 0);
        checkRejection(zeroChain, "invalid SysV hash header");
    }
    {
        auto oobBucket = baseImage;
        Io::WriteU32(oobBucket, 0x2688, 4);
        checkRejection(oobBucket, "invalid SysV hash bucket index");
    }
    {
        auto tableOob = baseImage;
        Io::WriteU32(tableOob, 0x2684, 0x2000);
        checkRejection(tableOob, "unmapped address");
    }
    {
        auto lastBucket = baseImage;
        Io::WriteU32(lastBucket, 0x2680, 2);
        Io::WriteU32(lastBucket, 0x268c, 1);
        checkRejection(lastBucket, "invalid SysV hash bucket index");
    }
    {
        auto chainPastSegment = baseImage;
        Io::WriteU32(chainPastSegment, 0x2680, 0x25e);
        checkRejection(chainPastSegment, "unmapped address");
    }
}

void sceTableBoundsInCodeInstructionCollector() {
    auto makeImage = [](const std::vector<std::pair<std::uint64_t, std::uint64_t>>& tags, const std::uint64_t sceOffset, const std::uint64_t sceSize, const bool duplicateSce = false) {
        std::vector<std::uint8_t> bytes(0x3000, 0);
        const std::array<std::uint8_t, 7> magic{0x7f, 'E', 'L', 'F', 2, 1, 1};
        std::copy(magic.begin(), magic.end(), bytes.begin());
        Io::WriteU16(bytes, 16, 3);
        Io::WriteU16(bytes, 18, 62);
        Io::WriteU32(bytes, 20, 1);
        Io::WriteU64(bytes, 24, 0x1000);
        bytes[0x1000] = 0xc3;
        bytes[0x1010] = 0x90;
        bytes[0x1011] = 0xc3;
        bytes[0x1020] = 0x90;
        bytes[0x1021] = 0xc3;
        bytes[0x1030] = 0x90;
        bytes[0x1031] = 0xc3;
        const std::size_t symBase = 0x2400;
        bytes[symBase + 24 + 4] = 0x12;
        Io::WriteU16(bytes, symBase + 24 + 6, 1);
        Io::WriteU64(bytes, symBase + 24 + 8, 0x1020);
        Io::WriteU64(bytes, symBase + 24 + 16, 2);
        bytes[symBase + 48 + 4] = 0x12;
        Io::WriteU16(bytes, symBase + 48 + 6, 1);
        Io::WriteU64(bytes, symBase + 48 + 8, 0x1030);
        Io::WriteU64(bytes, symBase + 48 + 16, 2);
        Io::WriteU64(bytes, symBase + 0x50, 0x2100);
        Io::WriteU64(bytes, symBase + 0x58, 8);
        Io::WriteU64(bytes, symBase + 0x60, 0x1010);
        Io::WriteU64(bytes, symBase + 0x70, 0x2108);
        Io::WriteU64(bytes, symBase + 0x78, (std::uint64_t{2} << 32) | 7);
        Io::WriteU64(bytes, symBase + 0x80, 0);
        const std::size_t dynOffset = 0x2000;
        for (std::size_t index = 0; index < tags.size(); ++index) {
            Io::WriteU64(bytes, dynOffset + index * 16, tags[index].first);
            Io::WriteU64(bytes, dynOffset + index * 16 + 8, tags[index].second);
        }
        Io::WriteU64(bytes, dynOffset + tags.size() * 16, 0);
        Io::WriteU64(bytes, dynOffset + tags.size() * 16 + 8, 0);
        const std::uint64_t dynSize = (tags.size() + 1) * 16;
        std::vector<Domain::ProgramHeader> headers{
            {1, 5, 0x1000, 0x1000, 0x1000, 0x40, 0x40, 0x1000},
            {1, 6, 0x2000, 0x2000, 0x2000, 0x1000, 0x1000, 0x1000},
            {2, 6, dynOffset, dynOffset, dynOffset, dynSize, dynSize, 8},
            {0x61000000, 4, sceOffset, 0, 0, sceSize, sceSize, 8},
        };
        if (duplicateSce) headers.push_back({0x61000000, 4, sceOffset, 0, 0, sceSize, sceSize, 8});
        return std::pair{std::move(bytes), std::move(headers)};
    };
    const auto expectRejection = [](const std::vector<std::uint8_t>& bytes, const std::vector<Domain::ProgramHeader>& headers, const std::string_view expected, const char* context) {
        try {
            (void)Relinker::CodeInstructionCollector().Collect(bytes, headers);
        } catch (const Domain::RelinkerException& error) {
            require(std::string_view(error.what()).find(expected) != std::string_view::npos, context);
            return;
        }
        throw std::runtime_error(context);
    };
    const std::vector<std::pair<std::uint64_t, std::uint64_t>> fullTags{
        {0x61000039, 0x00}, {0x6100003f, 72}, {0x6100003b, 24},
        {0x6100002f, 0x50}, {0x61000031, 24},
        {0x61000029, 0x70}, {0x6100002d, 24},
    };
    {
        const auto [bytes, headers] = makeImage(fullTags, 0x2400, 0x88);
        const auto instructions = Relinker::CodeInstructionCollector().Collect(bytes, headers);
        require(std::binary_search(instructions.begin(), instructions.end(), 0x1000), "SCE exact-boundary fixture missed entry");
        require(std::binary_search(instructions.begin(), instructions.end(), 0x1010), "SCE exact-boundary fixture missed RELA target");
        require(std::binary_search(instructions.begin(), instructions.end(), 0x1020), "SCE exact-boundary fixture missed SYMTAB target");
        require(std::binary_search(instructions.begin(), instructions.end(), 0x1030), "SCE exact-boundary fixture missed JMPREL target");
    }
    {
        const auto [bytes, headers] = makeImage({{0x61000039, 0x88}, {0x6100003f, 0}, {0x6100002f, 0x88}, {0x61000031, 0}, {0x61000029, 0x88}, {0x6100002d, 0}}, 0x2400, 0x88);
        const auto instructions = Relinker::CodeInstructionCollector().Collect(bytes, headers);
        require(std::binary_search(instructions.begin(), instructions.end(), 0x1000), "Empty SCE tables at exact PT_SCE_DYNLIBDATA end were rejected");
    }
    {
        const auto [bytes, headers] = makeImage(fullTags, 0x2400, 0x88, true);
        expectRejection(bytes, headers, "multiple PT_SCE_DYNLIBDATA segments", "Duplicate PT_SCE_DYNLIBDATA segments were accepted");
    }
    {
        const auto [bytes, headers] = makeImage(fullTags, 0x2400, 0x3000 - 0x2400 + 1);
        expectRejection(bytes, headers, "file range exceeds image", "PT_SCE_DYNLIBDATA extending past EOF was accepted");
    }
    {
        const auto [bytes, headers] = makeImage(fullTags, std::numeric_limits<std::uint64_t>::max() - 16, 32);
        expectRejection(bytes, headers, "file range exceeds image", "PT_SCE_DYNLIBDATA with overflowing offset was accepted");
    }
    {
        const auto [bytes, headers] = makeImage(fullTags, 0x2400, 0x87);
        expectRejection(bytes, headers, "SCE table exceeds PT_SCE_DYNLIBDATA", "DT_SCE_JMPREL extending past PT_SCE_DYNLIBDATA was accepted");
    }
    {
        const auto [bytes, headers] = makeImage({{0x61000039, 0x00}, {0x6100003f, 72}, {0x6100003b, 24}, {0x6100002f, 0x50}, {0x61000031, 24}}, 0x2400, 0x67);
        expectRejection(bytes, headers, "SCE table exceeds PT_SCE_DYNLIBDATA", "DT_SCE_RELA extending past PT_SCE_DYNLIBDATA was accepted");
    }
    {
        const auto [bytes, headers] = makeImage({{0x61000039, 0x00}, {0x6100003f, 72}, {0x6100003b, 24}}, 0x2400, 0x47);
        expectRejection(bytes, headers, "SCE table exceeds PT_SCE_DYNLIBDATA", "DT_SCE_SYMTAB extending past PT_SCE_DYNLIBDATA was accepted");
    }
    {
        const auto [bytes, headers] = makeImage({{0x6100002f, 0x89}, {0x61000031, 0}}, 0x2400, 0x88);
        expectRejection(bytes, headers, "SCE table exceeds PT_SCE_DYNLIBDATA", "Empty DT_SCE_RELA past PT_SCE_DYNLIBDATA was accepted");
    }
    {
        const auto [bytes, headers] = makeImage({{0x61000029, 0x89}, {0x6100002d, 0}}, 0x2400, 0x88);
        expectRejection(bytes, headers, "SCE table exceeds PT_SCE_DYNLIBDATA", "Empty DT_SCE_JMPREL past PT_SCE_DYNLIBDATA was accepted");
    }
    {
        const auto [bytes, headers] = makeImage({{0x61000039, 0x89}, {0x6100003f, 0}}, 0x2400, 0x88);
        expectRejection(bytes, headers, "SCE table exceeds PT_SCE_DYNLIBDATA", "Empty DT_SCE_SYMTAB past PT_SCE_DYNLIBDATA was accepted");
    }
    {
        auto [bytes, headers] = makeImage({{0x61000039, 0x2400}, {0x6100003f, 0}, {0x6100002f, 0x2450}, {0x61000031, 0}, {0x61000029, 0x2470}, {0x6100002d, 0}}, 0x2400, 0x88);
        headers.pop_back();
        const auto instructions = Relinker::CodeInstructionCollector().Collect(bytes, headers);
        require(std::binary_search(instructions.begin(), instructions.end(), 0x1000), "Empty SCE tables without PT_SCE_DYNLIBDATA were rejected");
    }
    {
        auto [bytes, headers] = makeImage(fullTags, 0x2400, 0x88);
        headers.pop_back();
        expectRejection(bytes, headers, "invalid SCE table", "Non-empty SCE tables without PT_SCE_DYNLIBDATA were accepted");
    }
}

void windowsToIntelKeepsSegmentAccesses() {
    TestProgress progress;
    const Relinker::Conversion converter(progress);
    Relinker::ConversionOptions options;
    options.Target = Relinker::TargetSystem::Windows;
    options.ToIntel = true;
    const auto withCode = [](const std::vector<std::uint8_t>& code) {
        auto bytes = fixture();
        Io::WriteU64(bytes, 64 + 32, code.size());
        Io::WriteU64(bytes, 64 + 40, code.size());
        const std::size_t tls = 64 + 3 * 56;
        Io::WriteU32(bytes, tls, 7);
        Io::WriteU32(bytes, tls + 4, 4);
        Io::WriteU64(bytes, tls + 8, 0x2000);
        Io::WriteU64(bytes, tls + 16, 0x2000);
        Io::WriteU64(bytes, tls + 24, 0x2000);
        Io::WriteU64(bytes, tls + 32, 8);
        Io::WriteU64(bytes, tls + 40, 8);
        Io::WriteU64(bytes, tls + 48, 8);
        std::copy(code.begin(), code.end(), bytes.begin() + 0x1000);
        return bytes;
    };
    const std::vector<std::uint8_t> clzero{0x0F, 0x01, 0xFC};
    const std::vector<std::uint8_t> fsRead{0x64, 0x48, 0x8B, 0x04, 0x25, 0x00, 0x00, 0x00, 0x00};
    const std::vector<std::uint8_t> gsRead{0x65, 0x48, 0x8B, 0x04, 0x25, 0x00, 0x00, 0x00, 0x00};
    const std::vector<std::uint8_t> add{0x48, 0x83, 0xC0, 0x01};
    const auto expectRefusal = [&](auto&& action, const char* message) {
        try {
            action();
        } catch (const Codegen::CodegenException& error) {
            require(
                std::string_view(error.what()).find("No room for a jump to the stub of CLZERO") != std::string_view::npos &&
                error.FailureOffset == 0x1000,
                message
            );
            return;
        }
        require(false, message);
    };
    for (const auto& segmentRead : {fsRead, gsRead}) {
        {
            auto code = clzero;
            code.insert(code.end(), segmentRead.begin(), segmentRead.end());
            code.push_back(0xC3);
            auto source = input();
            source.Executable = withCode(code);
            expectRefusal(
                [&] { static_cast<void>(converter.Convert(std::move(source), options)); },
                "Windows --to-intel executable lowering did not refuse moving a segment-prefixed access into a stub"
            );
        }
        {
            auto code = clzero;
            code.insert(code.end(), segmentRead.begin(), segmentRead.end());
            code.push_back(0xC3);
            auto source = input();
            source.Modules.push_back({"virtual/title/sce_module/plugin.prx", withCode(code)});
            expectRefusal(
                [&] { static_cast<void>(converter.Convert(std::move(source), options)); },
                "Windows --to-intel module lowering did not refuse moving a segment-prefixed access into a stub"
            );
        }
        {
            auto code = add;
            code.insert(code.end(), add.begin(), add.end());
            code.insert(code.end(), clzero.begin(), clzero.end());
            code.insert(code.end(), segmentRead.begin(), segmentRead.end());
            code.push_back(0xC3);
            auto source = input();
            source.Executable = withCode(code);
            source.Modules.push_back({"virtual/title/sce_module/plugin.prx", withCode(code)});
            const auto output = converter.Convert(std::move(source), options);
            require(output.Modules.size() == 1, "Windows --to-intel module with segment-prefixed access was not converted");
            require(std::search(output.Executable.begin(), output.Executable.end(), segmentRead.begin(), segmentRead.end()) == output.Executable.end(), "Windows --to-intel executable left an unrewritten segment-prefixed access");
            require(std::search(output.Modules.front().Bytes.begin(), output.Modules.front().Bytes.end(), segmentRead.begin(), segmentRead.end()) == output.Modules.front().Bytes.end(), "Windows --to-intel module left an unrewritten segment-prefixed access");
        }
    }
}

void streamingTlsValidationAndOverlapOrder() {
    TestProgress progress;
    const Relinker::Conversion converter(progress);
    Relinker::ConversionOptions options;
    options.Target = Relinker::TargetSystem::Windows;

    {
        auto bytes = fixture();
        const std::vector<std::uint8_t> code{
            0x64, 0x89, 0x04, 0x25, 0x28, 0x00, 0x00, 0x00,
            0x75, 0x01,
            0x64, 0x48, 0x8B, 0x04, 0x25, 0x28, 0x00, 0x00, 0x00,
            0xC3,
        };
        Io::WriteU64(bytes, 64 + 32, code.size());
        Io::WriteU64(bytes, 64 + 40, code.size());
        std::copy(code.begin(), code.end(), bytes.begin() + 0x1000);

        const auto count = Io::ReadU16(bytes, 56);
        std::vector<Domain::ProgramHeader> headers;
        for (std::size_t index = 0; index < count; ++index) {
            const auto at = 64 + index * 56;
            Domain::ProgramHeader header{};
            header.Type = Io::ReadU32(bytes, at);
            header.Flags = Io::ReadU32(bytes, at + 4);
            header.Offset = Io::ReadU64(bytes, at + 8);
            header.MappedAddress = Io::ReadU64(bytes, at + 16);
            header.PhysicalAddress = Io::ReadU64(bytes, at + 24);
            header.FileSize = Io::ReadU64(bytes, at + 32);
            header.MemorySize = Io::ReadU64(bytes, at + 40);
            header.Alignment = Io::ReadU64(bytes, at + 48);
            headers.push_back(header);
        }

        std::vector<Domain::VirtualAddress> entryRoots;
        bool visitorInvoked = false;
        bool overlapRejected = false;
        try {
            Relinker::CodeInstructionCollector().CollectEach(
                bytes, headers,
                [&](const Domain::ProgramHeader&, const Domain::VirtualAddress, const std::size_t, const bool) {
                    visitorInvoked = true;
                    throw std::runtime_error("Callback ran before instruction-boundary validation completed");
                },
                {}, &entryRoots);
        } catch (const Domain::RelinkerException& error) {
            overlapRejected = std::string_view(error.what()).find("overlapping instruction boundaries") != std::string_view::npos;
        }
        require(overlapRejected, "CollectEach did not reject later FS overlap");
        require(!visitorInvoked, "CollectEach invoked visitor callback before validation completed");
        require(entryRoots.empty(), "CollectEach published entryRoots before validation completed");

        auto source = input();
        source.Executable = bytes;
        bool conversionOverlapRejected = false;
        try {
            static_cast<void>(converter.Convert(std::move(source), options));
        } catch (const Domain::RelinkerException& error) {
            conversionOverlapRejected = std::string_view(error.what()).find("overlapping instruction boundaries") != std::string_view::npos;
        }
        require(conversionOverlapRejected, "Early unsupported TLS callback preempted later FS overlapping instruction validation");
    }

    {
        auto bytes = fixture();
        const std::vector<std::uint8_t> code{
            0xE8, 0x05, 0x00, 0x00, 0x00,
            0x90, 0x90, 0x90, 0x90, 0xC3,
            0xC3,
        };
        Io::WriteU64(bytes, 64 + 32, code.size());
        Io::WriteU64(bytes, 64 + 40, code.size());
        std::copy(code.begin(), code.end(), bytes.begin() + 0x1000);

        Domain::ProgramHeader firstExec{};
        firstExec.Type = 1;
        firstExec.Flags = 5;
        firstExec.Offset = 0x1000;
        firstExec.MappedAddress = 0x1000;
        firstExec.PhysicalAddress = 0x1000;
        firstExec.FileSize = 6;
        firstExec.MemorySize = 6;
        firstExec.Alignment = 0x1000;

        Domain::ProgramHeader overlappingExec = firstExec;
        overlappingExec.Offset = 0x1005;
        overlappingExec.MappedAddress = 0x1005;
        overlappingExec.PhysicalAddress = 0x1005;
        overlappingExec.FileSize = code.size() - 5;
        overlappingExec.MemorySize = code.size() - 5;

        Domain::ProgramHeader dynHeader{};
        dynHeader.Type = Io::ReadU32(bytes, 64 + 56);
        dynHeader.Flags = Io::ReadU32(bytes, 64 + 60);
        dynHeader.Offset = Io::ReadU64(bytes, 64 + 64);
        dynHeader.MappedAddress = Io::ReadU64(bytes, 64 + 72);
        dynHeader.PhysicalAddress = Io::ReadU64(bytes, 64 + 80);
        dynHeader.FileSize = Io::ReadU64(bytes, 64 + 88);
        dynHeader.MemorySize = Io::ReadU64(bytes, 64 + 96);
        dynHeader.Alignment = Io::ReadU64(bytes, 64 + 104);

        const std::vector<Domain::ProgramHeader> overlapHeaders{firstExec, overlappingExec, dynHeader};
        std::vector<Domain::VirtualAddress> entryRoots;
        std::vector<std::pair<std::size_t, Domain::VirtualAddress>> visited;
        bool rootsReadyOnFirstVisit = false;
        Relinker::CodeInstructionCollector().CollectEach(
            bytes, overlapHeaders,
            [&](const Domain::ProgramHeader& header, const Domain::VirtualAddress address, const std::size_t, const bool) {
                if (visited.empty()) {
                    rootsReadyOnFirstVisit = std::binary_search(entryRoots.begin(), entryRoots.end(), 0x1000) &&
                                             std::binary_search(entryRoots.begin(), entryRoots.end(), 0x100a);
                }
                const std::size_t headerIndex = static_cast<std::size_t>(&header - overlapHeaders.data());
                visited.emplace_back(headerIndex, address);
            },
            {}, &entryRoots);
        require(rootsReadyOnFirstVisit, "CollectEach did not publish all entryRoots before first callback");
        require(std::count(visited.begin(), visited.end(), std::pair<std::size_t, Domain::VirtualAddress>{0, 0x1005}) == 1,
                "Overlapping first executable header did not visit shared address 0x1005");
        require(std::count(visited.begin(), visited.end(), std::pair<std::size_t, Domain::VirtualAddress>{1, 0x1005}) == 1,
                "Overlapping second executable header did not visit shared address 0x1005");
    }
}

int main() {
    try {
        convert();
        backupCopies();
        runtimeLifecyclePolicy();
        fixedBase();
        scanning();
        branchAcrossSignedBoundary();
        fsAccessAfterLongZeroPadding();
        fsAccessAfterShortAmdOnlySite();
        diagnosticContext();
        cancellation();
        baseRelocations();
        runtimeDirectories();
        relocationValidation();
        sysvHashBoundsInCodeInstructionCollector();
        sceTableBoundsInCodeInstructionCollector();
        windowsToIntelKeepsSegmentAccesses();
        streamingTlsValidationAndOverlapOrder();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
