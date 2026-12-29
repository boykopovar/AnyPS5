#include <domain/Types.hpp>
#include <io/NativePath.hpp>
#include <elfpatcher/linux/LinuxElfPatcher.hpp>
#include <elfpatcher/general/SegmentFilter.hpp>
#include <elfpatcher/general/ElfConstants.hpp>
#include <elfpatcher/general/EntryStubBuilder.hpp>
#include <elfpatcher/general/ProgramHeaderLayoutBuilder.hpp>
#include <elfpatcher/general/SectionHeaderTableBuilder.hpp>
#include <elfpatcher/windows/WindowsElfPatcher.hpp>
#include <elfpatcher/windows/WindowsLoadImage.hpp>
#include <elfpatcher/macos/MacOsMachOPatcher.hpp>
#include <io/ByteWriter.hpp>
#include <io/BufferUtils.hpp>
#include <relinker/parsing/ElfReader.hpp>
#include <relinker/analysis/ValidationPolicy.hpp>
#include <relinker/analysis/SyscallScanner.hpp>
#include <relinker/analysis/CallSiteResolver.hpp>
#include <relinker/analysis/ReferencedTail.hpp>
#include <relinker/analysis/UnusedNidFilter.hpp>
#include <relinker/output/SysVDynamicSectionBuilder.hpp>
#include <relinker/output/CallRegistryWriter.hpp>
#include <relinker/pipeline/RelinkerPipeline.hpp>
#include <relinker/guest/GuestImage.hpp>
#include <codegen/IAmd64OnlyConverter.hpp>
#include <codegen/x86/RedZoneFramer.hpp>
#include <relinker/analysis/UnusedNidFilter/EhFrameReader.hpp>
#include <relinker/analysis/SceCodeExtent.hpp>
#include <elfpatcher/general/ElfConstants.hpp>
#include <map>
#include <codegen/CodegenException.hpp>
#include <algorithm>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>
#include <relinker/pipeline/Conversion.hpp>
#include <relinker/pipeline/RedZoneFraming.hpp>
#include <sstream>
#include <bit>
#include <domain/InputProgress.hpp>
#include <relinker/patching/GamePatch.hpp>

namespace Relinker {

Conversion::Conversion(Domain::IProgress& progress) : progress(progress) {}

ConversionOutput Conversion::Convert(ConversionInput input, const ConversionOptions& options) const try {
    Domain::InputProgress inputProgress(progress, Io::Utf8Path(input.InputPath));
    static_assert(std::endian::native == std::endian::little);
    if (options.Target != TargetSystem::Linux && options.Target != TargetSystem::Windows && options.Target != TargetSystem::MacOs) throw Domain::RelinkerException("Unknown target system");
    if (options.ToRosetta && (!options.ToIntel || options.Target == TargetSystem::Windows)) throw Domain::RelinkerException("Rosetta conversion requires Intel lowering and a non-Windows target");
    if (options.ToRosettaReportHostFeatures && !options.ToRosetta) throw Domain::RelinkerException("Rosetta host feature reporting requires --to-rosetta");
    if (options.ToRosettaReportHostFeatures && options.ToAvx) throw Domain::RelinkerException("Rosetta host feature reporting conflicts with --to-avx");
    if (options.ToAvx && (!options.ToIntel || options.Target != TargetSystem::MacOs)) throw Domain::RelinkerException("AVX conversion requires Intel lowering and a macOS target: only the macOS runtime skips the host CPU check");
    if (options.UnusedFilterLevel > 2) throw Domain::RelinkerException("Unused NID filter level must be 0, 1 or 2");
    if (options.FrameRedZone && options.Target != TargetSystem::Windows) throw Domain::RelinkerException("Red-zone framing requires a Windows target: only Windows exception dispatch writes below RSP");
    if (input.InputPath.empty() || input.OutputPath.empty()) throw Domain::RelinkerException("Input and output names are required");
    if (input.InputPath.lexically_normal() == input.OutputPath.lexically_normal()) throw Domain::RelinkerException("Executable output would overwrite the input executable");
    if (!input.Modules.empty() && input.ModuleRoot.empty()) throw Domain::RelinkerException("Module root is required");
    if (options.WindowsDiagnostics && options.Target != TargetSystem::Windows) throw Domain::RelinkerException("Windows diagnostics require the Windows target");
    if (options.LinuxFixedBase && options.Target != TargetSystem::Linux) throw Domain::RelinkerException("A fixed Linux base requires the Linux target");
    if (options.MacosFixedBase && options.Target != TargetSystem::MacOs) throw Domain::RelinkerException("A fixed macOS base requires the macOS target");
    if (options.LinuxPageZeroAlias && options.Target != TargetSystem::Linux) throw Domain::RelinkerException("The page-zero alias requires the Linux target");
    const bool windows = options.Target == TargetSystem::Windows;
    const bool macos = options.Target == TargetSystem::MacOs;
    for (const auto& [copy, kept, match] : RemoveBackupCopies(input.Modules, options.FunctionSymbolRoots))
        inputProgress.Message("Skipping backup copy: " + copy.lexically_relative(input.ModuleRoot).generic_string() + " (" + match + " as "
                              + kept.lexically_relative(input.ModuleRoot).generic_string() + ")\n");
    inputProgress.Report({Domain::ProgressStage::Executable, Io::Utf8Path(input.InputPath), 0, 1});
    auto sourceBytes = std::move(input.Executable);
    std::vector<GamePatch::AppliedPatch> appliedPatches;
    std::vector<GamePatch::PatchedRange> patchedRanges;
    if (!options.Patches.empty()) {
        auto patched = GamePatch::PatchTarget(sourceBytes, options.TargetName, options.Patches);
        patchedRanges = std::move(patched.Ranges);
        for (auto& patch : patched.Applied) {
            inputProgress.Message(GamePatch::FormatApplied(patch) + "\n");
            appliedPatches.push_back(std::move(patch));
        }
    }
    std::vector<Codegen::TrampolineSite> trampolines;
    std::optional<std::vector<Domain::CodeRange>> dataTables;
    std::vector<Domain::CodeRange> tables;
    {
        Relinker::ElfReader reader(std::move(sourceBytes));
        const auto segments = reader.ReadProgramHeaders();
        std::vector<Relinker::UnusedNidFilter::StrictCodeRegion> functions;
        Domain::VirtualAddress pltGot = 0;
        Domain::ByteCount pltRelocationsSize = 0;
        const bool sceImage = std::any_of(segments.begin(), segments.end(), [](const Domain::ProgramHeader& header) { return header.Type == Elfpatcher::PT_SCE_DYNLIBDATA; });
        if (sceImage || std::any_of(segments.begin(), segments.end(), [](const Domain::ProgramHeader& header) { return header.Type == Elfpatcher::PT_GNU_EH_FRAME; })) {
            for (const auto& header : segments)
                if (header.Type == Elfpatcher::PT_DYNAMIC)
                    for (const auto& tag : reader.ReadDynamicTags(header)) {
                        if (tag.Tag == Elfpatcher::DT_PLTGOT || tag.Tag == Elfpatcher::DT_OS_PLTGOT) pltGot = tag.Value;
                        if (tag.Tag == Elfpatcher::DT_PLTRELSZ || tag.Tag == Elfpatcher::DT_OS_PLTRELSZ) pltRelocationsSize = tag.Value;
                    }
            functions = Relinker::UnusedNidFilter::ReadExceptionFunctions(reader.GetRawBytes(), segments, {}, {});
        }
        tables = Relinker::DataTableRanges(reader.GetRawBytes(), segments, functions, pltGot, pltRelocationsSize);
        if (options.ToIntel) dataTables = tables;
        auto loweredData = tables;
        for (const auto& range : Relinker::SceTrailingDataRanges(reader.GetRawBytes(), segments, functions, pltGot, pltRelocationsSize)) loweredData.push_back(range);
        std::vector<Domain::CodeRange> unwindRanges;
        if (sceImage)
            for (const auto& function : functions)
                if (function.End > function.Begin) unwindRanges.push_back({function.Begin, function.End});
        const auto loweringTarget = options.ToIntel ? Codegen::Amd64OnlyTargetFor(options.ToRosetta, options.ToAvx) : Codegen::Amd64OnlyTarget::FlushOnly;
        auto converted = Codegen::MakeAmd64OnlyConverter(loweringTarget, [&](auto completed, auto total) { inputProgress.Report({Domain::ProgressStage::Lowering, {}, completed, total}); }, windows || macos, options.ToRosettaReportHostFeatures)->Convert(reader.TakeBytes(), segments, loweredData, unwindRanges, GamePatch::PatchedCode(patchedRanges));
        sourceBytes = std::move(converted.Bytes);
        trampolines = std::move(converted.Trampolines);
        GamePatch::CheckOverlaps(options.TargetName, patchedRanges, {.Reports = converted.Reports, .Trampolines = trampolines});
        std::map<std::string, std::size_t> stubsByName;
        const auto counted = [](const std::string& name) { return name == "VRSQRTPS" || name == "VRCPPS" || name == "VRSQRTSS" || name == "VRCPSS" || name == "256-bit store" || name == "scalar compare" || name == "scalar result"; };
        for (const auto& report : converted.Reports) {
            if (report.Lowering == Codegen::Amd64OnlyLowering::Kept)
                inputProgress.Message(Codegen::DescribeKept(report));
            else if (counted(report.InstructionName))
                ++stubsByName[report.InstructionName];
            else
                { std::ostringstream message; message << "Intel substitution: " << report.InstructionName << " at 0x" << std::hex << report.Offset << std::dec << " (" << report.OriginalLength << " bytes) -> " << (report.Lowering == Codegen::Amd64OnlyLowering::InPlace ? "in place " : "stub ") << report.ReplacementLength << " bytes\n"; inputProgress.Message(message.str()); }
        }
        for (const auto& [name, count] : stubsByName)
            { std::ostringstream message; message << "Intel substitution: " << name << " -> stub at " << count << " sites\n"; inputProgress.Message(message.str()); }
        { std::ostringstream message; message << "Intel conversion: " << converted.ReplacedCount << " in place, " << trampolines.size() << " stubs, " << converted.KeptCount << " kept\n"; inputProgress.Message(message.str()); }
    }

    auto elfReader = std::make_shared<Relinker::ElfReader>(std::move(sourceBytes));
    const std::shared_ptr<Relinker::ISyscallScanner> syscallScanner = options.SkipSyscallCheck ? Relinker::MakeNullSyscallScanner() : Relinker::MakeSyscallScanner(inputProgress, options.TrapSdkSyscallStubs);

    const auto pipeline = std::make_shared<Relinker::RelinkerPipeline>(
        elfReader,
        syscallScanner,
        Relinker::MakeCallSiteResolver(),
        std::make_shared<Relinker::ValidationPolicy>(),
        std::make_shared<Relinker::SysVDynamicSectionBuilder>(),
        options.UnusedFilterLevel == 2 ? Relinker::MakeStrictUnusedNidFilter(inputProgress) : Relinker::MakeUnusedNidFilter(),
        options.UnusedFilterLevel, inputProgress, options.FunctionSymbolRoots, options.LazyBinding, std::move(dataTables), options.Target == TargetSystem::Linux
    );

    { std::ostringstream message; message << "System: " << (windows ? "Windows" : macos ? "macOS" : "Linux") << "; unused-filter=" << options.UnusedFilterLevel << "\n"; inputProgress.Message(message.str()); }
    for (const auto& name : options.ExcludedModules) { std::ostringstream message; message << "Guest module excluded: " << name << '\n'; inputProgress.Message(message.str()); }
    auto result = pipeline->Relink();
    sourceBytes = elfReader->TakeBytes();
    for (const auto& patch : result.Patches) {
        if (patch.Offset > sourceBytes.size() || patch.Bytes.size() > sourceBytes.size() - patch.Offset)
            throw Domain::RelinkerException("Relinker patch exceeds source image", patch.Offset);
        for (std::size_t index = 0; index < patch.Bytes.size(); ++index) sourceBytes[patch.Offset + index] = patch.Bytes[index];
    }
    const auto intelSites = trampolines.size();
    std::vector<Codegen::RedZoneDisplacement> displacements;
    RedZoneCoverage redZoneCoverage;
    RedZoneImageSummary executableRedZone;
    std::optional<std::vector<RedZoneRvaRange>> executableRedZoneRanges;
    if (options.FrameRedZone) {
        const auto headers = Relinker::ElfReader(sourceBytes).ReadProgramHeaders();
        displacements = FrameImageRedZone(sourceBytes, headers, tables, trampolines, redZoneCoverage, [&](std::string_view text) { inputProgress.Message(text); }, Io::Utf8Path(input.InputPath.filename()), true, result.DynamicSection.RelaData, &executableRedZone);
        if (executableRedZone.Framed) executableRedZoneRanges = RedZoneRvaRanges(sourceBytes, result.OriginalHeaders, executableRedZone.Unframed);
    }
    GamePatch::CheckOverlaps(options.TargetName, patchedRanges, {.RelinkPatches = result.Patches, .RelaData = result.DynamicSection.RelaData, .RelaPltData = result.DynamicSection.RelaPltData, .RedZoneSites = std::span<const Codegen::TrampolineSite>(trampolines).subspan(intelSites), .RedZoneDisplacements = displacements});

    if (!options.Patches.empty()) {
        for (auto& module : input.Modules) {
            auto patched = GamePatch::PatchTarget(module.Bytes, GamePatch::ModuleTargetName(module.Path, input.ModuleRoot), options.Patches);
            module.PatchedRanges = std::move(patched.Ranges);
            for (auto& patch : patched.Applied) {
                inputProgress.Message(GamePatch::FormatApplied(patch) + "\n");
                appliedPatches.push_back(std::move(patch));
            }
        }
    }

    std::vector<Relinker::GuestArtifact> guestArtifacts;
    if (!input.Modules.empty() || !input.UnavailableModules.empty()) {
        guestArtifacts = Relinker::GuestModuleBuilder().Build(input.InputPath, input.OutputPath, result.DynamicSection, windows, macos, options.ToIntel, Codegen::Amd64OnlyTargetFor(options.ToRosetta, options.ToAvx), *syscallScanner, options.LazyBinding, options.OmitUnavailableDependencies, options.RunPath, options.ExcludedModules, input.ModuleRoot, input.RuntimeDirectories, std::move(input.Modules), inputProgress, options.FunctionSymbolRoots, options.ExecutableModules, options.ToRosettaReportHostFeatures, input.UnavailableModules, options.FrameRedZone ? &redZoneCoverage : nullptr);
        for (auto& entry : result.RegistryEntries) {
            if (!entry.Library.empty()) continue;
            const auto module = result.DynamicSection.ImportModules.find(entry.TargetOffset);
            if (module != result.DynamicSection.ImportModules.end()) entry.Library = module->second;
        }
    } else {
        for (const auto& name : options.ExecutableModules) inputProgress.Message("Warning: --executable-module " + name + " matches no needed module");
    }

    auto byteWriter = std::make_shared<Io::ByteWriter>();

    std::optional<std::uint64_t> linuxBase;
    if (!windows && !macos)
        linuxBase = options.LinuxFixedBase || options.LazyBinding ? options.LinuxFixedBase : std::optional<std::uint64_t>(Elfpatcher::Linux::DefaultFixedBase);
    if (options.LinuxPageZeroAlias && linuxBase && *linuxBase != 0 &&
        std::none_of(result.OriginalHeaders.begin(), result.OriginalHeaders.end(), [](const Domain::ProgramHeader& header) {
            return header.Type == Elfpatcher::PT_LOAD && header.MappedAddress == 0 && header.MemorySize != 0;
        }))
        inputProgress.Message("Warning: skipping --linux-page-zero-alias because there is no nonempty PT_LOAD at address 0\n");
    if (!windows && !macos && options.LazyBinding)
        inputProgress.Message("Warning: with --lazy-binding the Linux executable stays position independent and is not placed at 0x400000; a title whose own sceLibcMspaceCreate checks the 40-bit address window stops at start-up\n");
    std::shared_ptr<Elfpatcher::IElfPatcher> patcher;
    std::function<void(std::string_view)> patcherMessage;
    if (macos) {
        patcher = std::make_shared<Elfpatcher::MacOs::MacOsMachOPatcher>(options.MacosFixedBase.value_or(Elfpatcher::MacOs::DefaultFixedBase), [&](std::string_view text) { patcherMessage(text); }, options.TraceImports, options.FunctionSymbolRoots, Io::Utf8Path(input.OutputPath.filename()));
    } else if (windows) {
        patcher = std::make_shared<Elfpatcher::Windows::WindowsPePatcher>(options.WindowsGui, std::move(input.Icon), input.InputPath.parent_path() / "sce_sys" / "icon0.png", [&](auto completed, auto total) { inputProgress.Report({Domain::ProgressStage::Image, {}, completed, total}); }, options.WindowsFixedBase, options.TraceImports, [&](std::string_view text) { patcherMessage(text); }, Io::Utf8Path(input.OutputPath.filename()), options.FunctionSymbolRoots);
    } else {
        std::vector<std::uint64_t> jumpSlotOffsets;
        const auto& relaPlt = result.DynamicSection.RelaPltData;
        if (relaPlt.size() % 24 != 0) throw Domain::RelinkerException("Invalid PLT relocation table size");
        for (std::size_t entry = 0; entry < relaPlt.size(); entry += 24)
            if (static_cast<std::uint32_t>(Io::ReadU64(relaPlt, entry + 8)) == Elfpatcher::R_X86_64_JUMP_SLOT)
                jumpSlotOffsets.push_back(Io::ReadU64(relaPlt, entry));
        patcher = std::make_shared<Elfpatcher::Linux::LinuxElfPatcher>(
            std::make_shared<Elfpatcher::EntryStubBuilder>(),
            std::make_shared<Elfpatcher::ProgramHeaderLayoutBuilder>(
                std::make_shared<Elfpatcher::SegmentFilter>(options.LazyBinding, std::move(jumpSlotOffsets)),
                byteWriter
            ),
            std::make_shared<Elfpatcher::SectionHeaderTableBuilder>(byteWriter),
            byteWriter,
            linuxBase,
            options.TraceImports,
            options.LinuxPageZeroAlias
        );
    }

    if (options.FrameRedZone) {
        std::ostringstream message;
        message << "Red-zone framing: " << redZoneCoverage.Unframed << " of " << redZoneCoverage.Leaves << " red-zone leaves left unframed";
        if (redZoneCoverage.ImagesWithoutBounds != 0) message << ", " << redZoneCoverage.ImagesWithoutBounds << " images without function bounds";
        message << '\n';
        inputProgress.Message(message.str());
        std::static_pointer_cast<Elfpatcher::Windows::WindowsPePatcher>(patcher)->SetRedZoneRecord(RedZoneCoverageRecord(redZoneCoverage));
    }
    if (!windows) inputProgress.Report({Domain::ProgressStage::Image, Io::Utf8Path(input.InputPath), 0, 1});
    std::vector<std::uint8_t> executableBytes;
    try {
        if (windows && !appliedPatches.empty()) {
            const Elfpatcher::Windows::WindowsLoadImage image(sourceBytes, result.OriginalHeaders, false);
            for (auto& patch : appliedPatches)
                if (patch.Target == options.TargetName) patch.OutputRva = image.GetRva(patch.VirtualAddress);
        }
        const auto patch = [&](std::vector<std::uint8_t> bytes) { return patcher->Patch(std::move(bytes), result.OriginalHeaders, result.DynamicSection, result.OriginalPltGotVaddr, options.RunPath, options.LazyBinding, options.WindowsDiagnostics, trampolines); };
        if (windows || macos)
            executableBytes = WriteWithReferencedTail(result.DynamicSection, {}, [&](std::string_view text) { inputProgress.Message(text); }, [&](const std::function<void(std::string_view)>& message) {
                patcherMessage = message;
                return patch(result.DynamicSection.TailEntries ? sourceBytes : std::move(sourceBytes));
            });
        else
            executableBytes = patch(std::move(sourceBytes));
    } catch (Domain::RelinkerException& error) {
        if (error.InputPath.empty()) error.InputPath = Io::Utf8Path(input.InputPath);
        throw;
    }

    if (options.FrameRedZone && windows) {
        const bool marked = executableRedZone.Framed && executableRedZoneRanges && MarkRedZoneFramed(executableBytes, *executableRedZoneRanges);
        std::ostringstream summary;
        summary << "Red-zone framing: ";
        if (marked && executableRedZoneRanges->empty())
            summary << "the executable is marked as framed (0 leaves or code ranges left)";
        else if (marked)
            summary << "the executable is marked as framed except the ranges it lists (" << (executableRedZone.Skipped + executableRedZone.Unexamined) << " leaves or code ranges left, " << executableRedZoneRanges->size() << " listed in the mark)";
        else
            summary << "the executable is not marked as framed";
        summary << "; " << redZoneCoverage.UnmarkedGuestModules << " of " << redZoneCoverage.GuestModules << " guest modules are not marked\n";
        inputProgress.Message(summary.str());
    }

    if (!windows) inputProgress.Report({Domain::ProgressStage::Image, Io::Utf8Path(input.InputPath), 1, 1});
    std::string diagnostics;
    if (windows) diagnostics = std::static_pointer_cast<Elfpatcher::Windows::WindowsPePatcher>(patcher)->GetDiagnostics();
    if (options.Target == TargetSystem::Linux) {
        const auto& names = std::static_pointer_cast<Elfpatcher::Linux::LinuxElfPatcher>(patcher)->ImportNames();
        for (auto& entry : result.RegistryEntries) {
            if (!entry.Library.empty() || entry.Nid.find('#') != std::string::npos) continue;
            const auto name = names.find({entry.TargetOffset, entry.Nid});
            if (name != names.end()) entry.LinuxLookup = name->second;
        }
    }
    inputProgress.Report({Domain::ProgressStage::Executable, Io::Utf8Path(input.InputPath), 1, 1});
    return {std::move(executableBytes), std::move(guestArtifacts), std::move(result), std::move(diagnostics), std::move(appliedPatches), linuxBase};
} catch (Domain::RelinkerException& error) {
    if (error.InputPath.empty()) error.InputPath = Io::Utf8Path(input.InputPath);
    throw;
}

}
