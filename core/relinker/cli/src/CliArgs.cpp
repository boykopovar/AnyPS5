#include <Cli.hpp>
#include <io/NativePath.hpp>
#include <charconv>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <algorithm>
#include <iterator>
#include <string_view>
#include <system_error>

namespace Cli {

const char* Usage() {
    return "Usage: relinker [options] <input> <output>\n"
           "Input: ELF or decrypted SELF (eboot.bin); guest modules may use either format.\n"
           "       relinker --verify-patches <file> [--verify-output] [options] <path>\n"
           "\n"
           "Output:\n"
           "  --windows                      Produce a Windows PE executable.\n"
           "  --macos                        Produce an x86-64 Mach-O executable; bundled modules become Mach-O libraries.\n"
           "  --windows-diagnostics          Include startup dependency diagnostics. Requires --windows.\n"
           "  --windows-gui                  Select the Windows GUI subsystem. Requires --windows.\n"
           "  --to-intel                     Convert supported AMD-only instructions for Intel CPUs.\n"
           "  --to-rosetta                   Convert as --to-intel and lower what Rosetta lacks too. Implies --to-intel.\n"
           "  --rosetta-report-host-features With --to-rosetta, make CPUID report the features Rosetta executes although it\n"
           "                                 reports them clear. Output assumes a tested Rosetta host and can fault on older\n"
           "                                 ones.\n"
           "  --to-avx                       Convert as --to-intel and lower BMI1, BMI2, LZCNT, MOVBE, CLWB and RDPID for\n"
           "                                 CPUs with AVX but without AVX2. Implies --to-intel. Requires --macos.\n"
           "  --frame-red-zone               Windows: frame the functions of the executable and of every guest module that keep\n"
           "                                 values below RSP, so an exception on a guest thread cannot overwrite them, and\n"
           "                                 mark each image where none is left. Page tracking and read traps need the mark.\n"
           "                                 On by default for --windows in a build with the Kyty backend.\n"
           "  --no-frame-red-zone            Windows: do not frame them, which is the default outside a build with the Kyty backend.\n"
           "  --rpath <path>                 System library search path. Default: $ORIGIN/libs.\n"
           "  --omit-unavailable-dependencies Linux: leave out a module dependency that no module provides, no import uses\n"
           "                                 and no run path directory holds at conversion time.\n"
           "  --registry                     Write <output-stem>.registry.json beside the output.\n"
           "  --autorun                      Run the output after conversion and print its exit code.\n"
           "  --dry-run                      Convert in memory and list planned outputs without writing them.\n"
           "  --dry-run-json                 Like --dry-run, but print the plan as JSON.\n"
           "\n"
           "Layout:\n"
           "  --sce-module-path <path>       Parent of the module directories. Default: the input file's directory.\n"
           "  --module-dir <dir>             Also relink the modules of this directory. Repeatable.\n"
           "  --executable <path>            Also convert another executable of the title. Repeatable.\n"
           "  --windows-fixed-base <address> Map the lowest load page at a fixed Windows address instead of 0x400000.\n"
           "  --linux-fixed-base <address>   Load the Linux executable at a fixed address instead of 0x400000.\n"
           "  --linux-page-zero-alias        Linux: when the input's lowest PT_LOAD has p_vaddr 0 and the image is\n"
           "                                 rebased to a non-zero fixed base, map one page of it at address 0 too.\n"
           "  --macos-fixed-base <address>   Map the lowest load page of the macOS executable at a fixed address instead of 0x400000.\n"
           "\n"
           "Patches:\n"
           "  --patches <file>               Apply the byte patches of this file.\n"
           "  --no-patches                   Do not apply patches or discover relinker-patches.toml.\n"
           "  --verify-patches <file>        Check a patch file against <path> without writing anything.\n"
           "  --verify-output                With --verify-patches, treat <path> as converted output.\n"
           "\n"
           "Imports:\n"
           "  --trace-imports                Pass each function import through the libc.prx call tracer.\n"
           "  --executable-module <name>     Bind a needed module of this name (case-sensitive) to the executable. Repeatable.\n"
           "  unused-filter=0                Keep all imported NID references (default).\n"
           "  unused-filter=1                Filter unused non-PLT imports; preserve PLT imports.\n"
           "  unused-filter=2                Strict unused-import analysis; unsupported cases are an error.\n"
           "\n"
           "Deprecated:\n"
           "  --skip-sce-module              Disable bundled module processing.\n"
           "  --exclude-sce-module <file>    Exclude a bundled module by filename. Repeatable.\n"
           "  --skip-syscall-check           Disable syscall scanning.\n"
           "  --trap-sdk-syscall-stubs       Replace recognized SDK syscall stubs with a trap. For debugging only.\n"
           "  --lazy-binding                 Deprecated. Enable lazy symbol binding instead of eager binding.\n"
           "\n"
           "Other:\n"
           "  --function-symbol-roots        Analyze function symbols as entry points instead of sized ranges.\n"
           "  --help                         Print this help and exit with code 0.\n"
           "  --version                      Print the build revision and exit with code 0.\n"
           "  --                             Treat all remaining arguments as paths.\n"
           "  Exit codes: 0 success, help or version, 1 invalid arguments or a patch mismatch, 2 conversion failed.\n"
           "Example: relinker input.elf output.elf";
}

namespace {

constexpr std::string_view kVerifyRejectedOptions[] = {
    "--dry-run", "--dry-run-json",
    "--windows", "--macos", "--windows-gui", "--windows-diagnostics", "--windows-fixed-base", "--trace-imports", "--linux-fixed-base", "--linux-page-zero-alias", "--macos-fixed-base",
    "--to-intel", "--to-rosetta", "--to-avx", "--frame-red-zone", "--no-frame-red-zone", "--skip-syscall-check", "--trap-sdk-syscall-stubs", "--function-symbol-roots", "unused-filter=",
    "--rosetta-report-host-features",
    "--rpath", "--registry", "--omit-unavailable-dependencies", "--executable-module", "--lazy-binding", "--autorun", "--patches", "--no-patches",
};

constexpr std::string_view kModuleDiscoveryOptions[] = {"--sce-module-path", "--module-dir", "--exclude-sce-module", "--skip-sce-module"};

template<std::size_t Count>
bool IsOneOf(const std::string& option, const std::string_view (&names)[Count]) {
    return std::find(std::begin(names), std::end(names), option) != std::end(names);
}

}

static std::uint64_t ParseFixedBase(std::string_view value, const std::uint64_t lowest, const char* error) {
    constexpr std::uint64_t highest = 0x7fffffff0000;
    constexpr std::uint64_t alignment = 0x10000;
    const bool hexadecimal = value.starts_with("0x") || value.starts_with("0X");
    if (hexadecimal) value.remove_prefix(2);
    std::uint64_t address = 0;
    const auto parsed = std::from_chars(value.data(), value.data() + value.size(), address, hexadecimal ? 16 : 10);
    if (value.empty() || parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size() || address < lowest || address > highest || address % alignment != 0)
        throw std::runtime_error(error);
    return address;
}

Args ParseArgs(int argc, char* argv[]) {
    Args args;
    bool unusedFilterSpecified = false;
    bool runPathSpecified = false;
    bool sceModulePathSpecified = false;
    bool optionsEnded = false;
    std::vector<std::string> givenOptions;
    const auto addPositional = [&](const std::string& path) {
        if (path.empty()) throw std::runtime_error("input and output paths must be nonempty");
        if (args.inputPath.empty()) args.inputPath = path;
        else if (args.outputPath.empty()) args.outputPath = path;
        else throw std::runtime_error("unexpected argument: " + path);
    };

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (optionsEnded) {
            addPositional(arg);
            continue;
        }
        if (arg == "--") {
            optionsEnded = true;
            continue;
        }
        if (arg.rfind("--", 0) == 0) givenOptions.push_back(arg);
        else if (arg.rfind("unused-filter=", 0) == 0) givenOptions.push_back("unused-filter=");
        if (arg == "--help") {
            args.showHelp = true;
        } else if (arg == "--version") {
            args.showVersion = true;
        } else if (arg == "--windows-fixed-base") {
            if (args.windowsFixedBase) throw std::runtime_error("--windows-fixed-base cannot be repeated");
            if (i + 1 >= argc || std::string(argv[i + 1]).empty() || std::string(argv[i + 1]).starts_with("--"))
                throw std::runtime_error("--windows-fixed-base requires an address");
            args.windowsFixedBase = ParseFixedBase(argv[++i], 0x20000, "--windows-fixed-base requires a 64 KiB-aligned address from 0x20000 through 0x7fffffff0000");
        } else if (arg == "--linux-fixed-base") {
            if (args.linuxFixedBase) throw std::runtime_error("--linux-fixed-base cannot be repeated");
            if (i + 1 >= argc || std::string_view(argv[i + 1]).empty() || std::string_view(argv[i + 1]).starts_with("--"))
                throw std::runtime_error("--linux-fixed-base requires an address");
            args.linuxFixedBase = ParseFixedBase(argv[++i], 0x10000, "--linux-fixed-base requires a 64 KiB-aligned address from 0x10000 through 0x7fffffff0000");
        } else if (arg == "--linux-page-zero-alias") {
            args.linuxPageZeroAlias = true;
        } else if (arg == "--macos-fixed-base") {
            if (args.macosFixedBase) throw std::runtime_error("--macos-fixed-base cannot be repeated");
            if (i + 1 >= argc || std::string_view(argv[i + 1]).empty() || std::string_view(argv[i + 1]).starts_with("--"))
                throw std::runtime_error("--macos-fixed-base requires an address");
            args.macosFixedBase = ParseFixedBase(argv[++i], 0x20000, "--macos-fixed-base requires a 64 KiB-aligned address from 0x20000 through 0x7fffffff0000");
        } else if (arg == "--skip-syscall-check") {
            args.skipSyscallCheck = true;
        } else if (arg == "--trap-sdk-syscall-stubs") {
            args.trapSdkSyscallStubs = true;
        } else if (arg == "--function-symbol-roots") {
            args.functionSymbolRoots = true;
        } else if (arg == "--skip-sce-module") {
            args.skipSceModule = true;
        } else if (arg == "--sce-module-path") {
            if (sceModulePathSpecified) throw std::runtime_error("--sce-module-path must be specified once");
            if (i + 1 >= argc || std::string(argv[i + 1]).empty() || std::string(argv[i + 1]).starts_with("--")) throw std::runtime_error("--sce-module-path requires a nonempty path");
            args.sceModulePath = argv[++i];
            sceModulePathSpecified = true;
        } else if (arg == "--exclude-sce-module") {
            if (i + 1 >= argc || std::string_view(argv[i + 1]).empty())
                throw std::runtime_error("--exclude-sce-module requires a file name");
            args.excludedSceModules.insert(argv[++i]);
        } else if (arg == "--executable-module") {
            const std::string_view name = i + 1 < argc ? argv[i + 1] : "";
            if (name.empty() || name.starts_with("--") || name == "unused-filter" || name.starts_with("unused-filter=") ||
                name.find_first_of("/\\:$\r\n") != std::string_view::npos)
                throw std::runtime_error("--executable-module requires a module name");
            args.executableModules.insert(argv[++i]);
        } else if (arg == "--module-dir") {
            if (i + 1 >= argc || std::string_view(argv[i + 1]).empty())
                throw std::runtime_error("--module-dir requires a directory");
            args.moduleDirectories.push_back(argv[++i]);
        } else if (arg == "--executable") {
            if (i + 1 >= argc || std::string(argv[i + 1]).empty() || std::string(argv[i + 1]).starts_with("--")) throw std::runtime_error("--executable requires a nonempty path");
            args.executables.push_back(argv[++i]);
        } else if (arg == "--to-intel") {
            args.toIntel = true;
        } else if (arg == "--frame-red-zone") {
            args.frameRedZone = true;
        } else if (arg == "--no-frame-red-zone") {
            args.noFrameRedZone = true;
        } else if (arg == "--to-rosetta") {
            args.toRosetta = true;
            args.toIntel = true;
        } else if (arg == "--rosetta-report-host-features") {
            args.toRosettaReportHostFeatures = true;
        } else if (arg == "--to-avx") {
            args.toAvx = true;
            args.toIntel = true;
        } else if (arg.rfind("unused-filter=", 0) == 0) {
            const std::string value = arg.substr(14);
            if (unusedFilterSpecified || value.size() != 1 || value[0] < '0' || value[0] > '2')
                throw std::runtime_error("unused-filter must be specified once with a value of 0, 1 or 2");
            args.unusedFilterLevel = static_cast<std::uint32_t>(value[0] - '0');
            unusedFilterSpecified = true;
        } else if (arg == "--patches") {
            if (!args.patchesPath.empty()) throw std::runtime_error("--patches cannot be repeated");
            if (i + 1 >= argc || std::string(argv[i + 1]).empty() || std::string(argv[i + 1]).starts_with("--")) throw std::runtime_error("--patches requires a file");
            args.patchesPath = argv[++i];
        } else if (arg == "--no-patches") {
            args.noPatches = true;
        } else if (arg == "--verify-patches") {
            if (!args.verifyPatchesPath.empty()) throw std::runtime_error("--verify-patches cannot be repeated");
            if (i + 1 >= argc || std::string(argv[i + 1]).empty() || std::string(argv[i + 1]).starts_with("--")) throw std::runtime_error("--verify-patches requires a file");
            args.verifyPatchesPath = argv[++i];
        } else if (arg == "--verify-output") {
            args.verifyOutput = true;
        } else if (arg == "--registry") {
            args.writeRegistry = true;
        } else if (arg == "--rpath") {
            if (runPathSpecified) throw std::runtime_error("--rpath cannot be repeated");
            if (i + 1 >= argc)
                throw std::runtime_error("--rpath requires a value");
            args.runPath = argv[++i];
            runPathSpecified = true;
        } else if (arg == "--windows") {
            args.toWindows = true;
        } else if (arg == "--macos") {
            args.toMacos = true;
        } else if (arg == "--lazy-binding") {
            args.lazyBinding = true;
        } else if (arg == "--omit-unavailable-dependencies") {
            args.omitUnavailableDependencies = true;
        } else if (arg == "--autorun") {
            args.autorun = true;
        } else if (arg == "--dry-run" || arg == "--dry-run-json") {
            args.dryRun = true;
            args.dryRunJson = args.dryRunJson || arg == "--dry-run-json";
        } else if (arg == "--windows-diagnostics") {
            args.windowsDiagnostics = true;
        } else if (arg == "--windows-gui") {
            args.windowsGui = true;
        } else if (arg == "--trace-imports") {
            args.traceImports = true;
        } else if (arg.rfind("--", 0) == 0 || arg == "unused-filter") {
            throw std::runtime_error("unknown option: " + arg);
        } else {
            addPositional(arg);
        }
    }

    const bool verifying = !args.verifyPatchesPath.empty();
    if (args.dryRun && args.autorun)
        throw std::runtime_error(args.dryRunJson ? "--dry-run-json conflicts with --autorun" : "--dry-run conflicts with --autorun");
    if (args.verifyOutput && !verifying) throw std::runtime_error("--verify-output requires --verify-patches");
    if (!args.patchesPath.empty() && args.noPatches) throw std::runtime_error("--patches conflicts with --no-patches");
    if (verifying) {
        for (const auto& option : givenOptions) {
            if (IsOneOf(option, kVerifyRejectedOptions))
                throw std::runtime_error(option + " cannot be used with --verify-patches");
            if (args.verifyOutput && IsOneOf(option, kModuleDiscoveryOptions))
                throw std::runtime_error("module discovery options have no effect with --verify-output");
        }
        if (!args.outputPath.empty()) throw std::runtime_error("unexpected argument: " + args.outputPath);
    }

    if (args.skipSceModule && sceModulePathSpecified) throw std::runtime_error("--sce-module-path conflicts with --skip-sce-module");

    if (args.skipSyscallCheck && args.trapSdkSyscallStubs) throw std::runtime_error("--skip-syscall-check conflicts with --trap-sdk-syscall-stubs");

    if (args.skipSceModule && !args.excludedSceModules.empty())
        throw std::runtime_error("--exclude-sce-module conflicts with --skip-sce-module");

    if (args.skipSceModule && !args.executableModules.empty())
        throw std::runtime_error("--executable-module conflicts with --skip-sce-module");

    if (!args.executables.empty() && !args.executableModules.empty())
        throw std::runtime_error("--executable-module conflicts with --executable");

    if (args.skipSceModule && !args.moduleDirectories.empty())
        throw std::runtime_error("--module-dir conflicts with --skip-sce-module");

    if (args.skipSceModule && !args.executables.empty())
        throw std::runtime_error("--executable conflicts with --skip-sce-module");

    if (args.toWindows && args.toMacos)
        throw std::runtime_error("--windows conflicts with --macos");
    if (args.toRosetta && args.toWindows)
        throw std::runtime_error("--to-rosetta conflicts with --windows");
    if (args.toRosettaReportHostFeatures && !args.toRosetta)
        throw std::runtime_error("--rosetta-report-host-features requires --to-rosetta");
    if (args.toRosettaReportHostFeatures && args.toAvx)
        throw std::runtime_error("--rosetta-report-host-features conflicts with --to-avx");
    if (args.toAvx && !args.toMacos)
        throw std::runtime_error("--to-avx requires --macos");
    if (args.windowsDiagnostics && !args.toWindows)
        throw std::runtime_error("--windows-diagnostics requires --windows");
    if (args.frameRedZone && !args.toWindows)
        throw std::runtime_error("--frame-red-zone requires --windows");
    if (args.noFrameRedZone && !args.toWindows)
        throw std::runtime_error("--no-frame-red-zone requires --windows");
    if (args.frameRedZone && args.noFrameRedZone)
        throw std::runtime_error("--frame-red-zone conflicts with --no-frame-red-zone");
#if defined(ANYPS5_KYTY)
    if (args.toWindows && !args.noFrameRedZone) args.frameRedZone = true;
#endif

    if (args.windowsGui && !args.toWindows)
        throw std::runtime_error("--windows-gui requires --windows");

    if (args.windowsFixedBase && !args.toWindows)
        throw std::runtime_error("--windows-fixed-base requires --windows");
    if (args.traceImports && args.lazyBinding)
        throw std::runtime_error("--trace-imports conflicts with --lazy-binding");
    if (args.linuxFixedBase && (args.toWindows || args.toMacos))
        throw std::runtime_error("--linux-fixed-base cannot be used with --windows or --macos");
    if (args.linuxFixedBase && args.lazyBinding)
        throw std::runtime_error("--linux-fixed-base conflicts with --lazy-binding");
    if (args.linuxPageZeroAlias && (args.toWindows || args.toMacos))
        throw std::runtime_error("--linux-page-zero-alias cannot be used with --windows or --macos");
    if (args.omitUnavailableDependencies && (args.toWindows || args.toMacos))
        throw std::runtime_error("--omit-unavailable-dependencies cannot be used with --windows or --macos");
    if (args.macosFixedBase && !args.toMacos)
        throw std::runtime_error("--macos-fixed-base requires --macos");

    if (!args.showHelp && !args.showVersion && (args.inputPath.empty() || (!verifying && args.outputPath.empty())))
        throw std::runtime_error(Usage());


    if (!sceModulePathSpecified && !args.skipSceModule && !args.inputPath.empty() && !args.verifyOutput) args.sceModulePath = Io::Utf8Path(Io::AbsolutePath(Io::NativePath(args.inputPath)).parent_path());

    return args;
}

}
