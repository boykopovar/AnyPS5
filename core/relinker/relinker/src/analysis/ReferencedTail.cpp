#include <relinker/analysis/ReferencedTail.hpp>
#include <relinker/analysis/CodeInstructionCollector.hpp>
#include <codegen/CodegenException.hpp>
#include <elfpatcher/general/ElfConstants.hpp>
#include <algorithm>
#include <bit>
#include <limits>
#include <set>
#include <sstream>
#include <string>

namespace Relinker {

ReferencedTail ScanReferencedTail(ISyscallScanner& scanner, Domain::IProgress& progress, const std::vector<std::uint8_t>& bytes, const std::vector<ProgramHeader>& headers, const std::string_view input, const std::optional<VirtualAddress> pathconfSlot) {
    ReferencedTail result;
    if (!scanner.Scans() || std::none_of(headers.begin(), headers.end(), [](const auto& header) { return header.Type == Elfpatcher::PT_SCE_DYNLIBDATA; })) return result;
    std::set<VirtualAddress> anchors;
    std::vector<CodeRange> ranges;
    std::vector<VirtualAddress> instructions;
    const auto skip = [&](const std::string& reason, const std::string_view code = "the code before it") {
        progress.Message("Code after the SCE code end is not checked for syscalls, as " + std::string(code) + " cannot be analyzed: " + reason + "\n");
        return result;
    };
    try {
        instructions = CodeInstructionCollector().Collect(bytes, headers, [&](auto completed, auto total) { progress.Report({Domain::ProgressStage::Decode, std::string(input), completed, total}); }, &anchors, {}, false, {}, &ranges);
    } catch (const TailCodeException& error) {
        return skip(error.Describe(), "it");
    } catch (const RelinkerException& error) {
        return skip(error.what());
    } catch (const Codegen::CodegenException& error) {
        return skip(error.what());
    }
    for (const auto& range : ranges) {
        const auto size = range.End - range.Begin;
        const auto header = std::find_if(headers.begin(), headers.end(), [&](const auto& candidate) {
            return candidate.Type == Elfpatcher::PT_LOAD && (candidate.Flags & 1) != 0 && range.Begin >= candidate.MappedAddress && range.Begin - candidate.MappedAddress < candidate.FileSize && size <= candidate.FileSize - (range.Begin - candidate.MappedAddress);
        });
        if (header == headers.end()) throw RelinkerException("Referenced code range exceeds its executable segment", range.Begin);
        const auto offset = header->Offset + (range.Begin - header->MappedAddress);
        const std::vector<std::uint8_t> code(bytes.begin() + static_cast<std::ptrdiff_t>(offset), bytes.begin() + static_cast<std::ptrdiff_t>(offset + size));
        const auto trap = [&](const std::size_t at) {
            if (!std::binary_search(instructions.begin(), instructions.end(), range.Begin + at)) throw RelinkerException("Syscall trap patch starts inside an instruction", range.Begin + at);
            if (at > code.size() || code.size() - at < 2) throw RelinkerException("Syscall trap patch exceeds the referenced code", range.Begin + at);
            result.Patches.push_back({offset + at, {0x0F, 0x0B}});
            result.Continuations.push_back(range.Begin + at + 2);
        };
        std::vector<RoutedSyscallStub> stubs;
        for (const auto at : scanner.ScanCodeSectionForSyscalls(code, range.Begin, code.size(), input, {}, &stubs)) trap(at);
        for (const auto& stub : stubs) {
            const auto address = range.Begin + stub.StubOffset;
            if (stub.SyscallNumber != 191 || stub.StubLength != 13 || stub.StubOffset > code.size() || code.size() - stub.StubOffset < stub.StubLength)
                throw RelinkerException("Unsupported syscall route patch", address);
            if (!std::binary_search(instructions.begin(), instructions.end(), address)) throw RelinkerException("Syscall route starts inside an instruction", address);
            if (!pathconfSlot) {
                if (!scanner.TrapsSdkStubs())
                    throw RelinkerException("Homebrew ps5-payload-dev syscall stub 191 cannot be routed: missing libkernel pathconf import; --trap-sdk-syscall-stubs replaces the stub's syscall with UD2", address);
                trap(stub.StubOffset + 10);
                continue;
            }
            if (const auto inside = anchors.upper_bound(address); inside != anchors.end() && *inside < address + stub.StubLength)
                throw RelinkerException("Syscall route would overwrite an interior reference", *inside);
            const auto distance = std::bit_cast<std::int64_t>(*pathconfSlot - (address + 6));
            if (distance < std::numeric_limits<std::int32_t>::min() || distance > std::numeric_limits<std::int32_t>::max())
                throw RelinkerException("Syscall stub relocation distance exceeds 32-bit displacement", address);
            const auto displacement = static_cast<std::uint32_t>(static_cast<std::int32_t>(distance));
            result.Patches.push_back({offset + stub.StubOffset, {0xFF, 0x25,
                static_cast<std::uint8_t>(displacement), static_cast<std::uint8_t>(displacement >> 8),
                static_cast<std::uint8_t>(displacement >> 16), static_cast<std::uint8_t>(displacement >> 24),
                0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90}});
            result.Routed = true;
            std::ostringstream message;
            message << "Routing SDK syscall stub 191 at code offset 0x" << std::hex << address << '\n';
            progress.Message(message.str());
        }
    }
    return result;
}

}
