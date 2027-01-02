#include <relinker/analysis/ReferencedTail.hpp>
#include <relinker/analysis/CodeInstructionCollector.hpp>
#include <relinker/analysis/SdkSyscallRouteImport.hpp>
#include <codegen/CodegenException.hpp>
#include <elfpatcher/general/ElfConstants.hpp>
#include <algorithm>
#include <bit>
#include <limits>
#include <sstream>
#include <string>

namespace Relinker {

std::string DescribeFailure(const RelinkerException& error) {
    if (!error.HasFailureOffset) return error.what();
    std::ostringstream text;
    text << error.what() << " (offset 0x" << std::hex << error.FailureOffset << ')';
    return text.str();
}

std::string TailWarning(const std::string_view input, const std::string& failure) {
    return "Warning: " + (input.empty() ? std::string("the executable") : std::string(input)) + ": code after the SCE code end stays as it is: " + failure + "\n";
}

ReferencedTail ScanReferencedTail(ISyscallScanner& scanner, Domain::IProgress& progress, const std::vector<std::uint8_t>& bytes, const std::vector<ProgramHeader>& headers, const std::string_view input, const RouteSlotLookup& findRouteSlot) {
    ReferencedTail result;
    if (std::none_of(headers.begin(), headers.end(), [](const auto& header) { return header.Type == Elfpatcher::PT_SCE_DYNLIBDATA; })) return result;
    result.Continuations.emplace();
    if (!scanner.Scans()) return result;
    std::vector<VirtualAddress> anchors;
    std::vector<CodeRange> ranges;
    std::vector<VirtualAddress> instructions;
    std::vector<std::string> messages;
    std::string failure;
    try {
        instructions = CodeInstructionCollector().Collect(bytes, headers, [&](auto completed, auto total) { progress.Report({Domain::ProgressStage::Decode, std::string(input), completed, total}); }, &anchors, {}, false, result.Continuations, &ranges);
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
                result.Continuations->push_back(range.Begin + at + 2);
            };
            std::vector<RoutedSyscallStub> stubs;
            for (const auto at : scanner.ScanCodeSectionForSyscalls(code, range.Begin, code.size(), input, {}, &stubs)) trap(at);
            for (const auto& stub : stubs) {
                const auto address = range.Begin + stub.StubOffset;
                const auto* route = FindSdkSyscallRoute(stub.SyscallNumber);
                if (route == nullptr || stub.StubLength != 13 || stub.StubOffset > code.size() || code.size() - stub.StubOffset < stub.StubLength)
                    throw RelinkerException("Unsupported syscall route patch", address);
                if (!std::binary_search(instructions.begin(), instructions.end(), address)) throw RelinkerException("Syscall route starts inside an instruction", address);
                const auto slot = findRouteSlot(*route, address + 6);
                if (!slot) {
                    if (!scanner.TrapsSdkStubs())
                        throw RelinkerException(SdkSyscallRouteFailure(*route, {}, "code after the SCE code end gets no new import"), address);
                    trap(stub.StubOffset + 10);
                    continue;
                }
                if (const auto inside = std::upper_bound(anchors.begin(), anchors.end(), address); inside != anchors.end() && *inside < address + stub.StubLength)
                    throw RelinkerException("Syscall route would overwrite an interior reference", *inside);
                const auto distance = std::bit_cast<std::int64_t>(*slot - (address + 6));
                if (distance < std::numeric_limits<std::int32_t>::min() || distance > std::numeric_limits<std::int32_t>::max())
                    throw RelinkerException("Syscall stub relocation distance exceeds 32-bit displacement", address);
                const auto displacement = static_cast<std::uint32_t>(static_cast<std::int32_t>(distance));
                result.Patches.push_back({offset + stub.StubOffset, {0xFF, 0x25,
                    static_cast<std::uint8_t>(displacement), static_cast<std::uint8_t>(displacement >> 8),
                    static_cast<std::uint8_t>(displacement >> 16), static_cast<std::uint8_t>(displacement >> 24),
                    0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90}});
                result.RouteSlots.push_back(*slot);
                std::ostringstream message;
                message << "Routing SDK syscall stub " << route->Number << " at code offset 0x" << std::hex << address << '\n';
                messages.push_back(message.str());
            }
        }
        for (const auto& message : messages) progress.Message(message);
        return result;
    } catch (const RelinkerException& error) {
        failure = DescribeFailure(error);
    } catch (const Codegen::CodegenException& error) {
        failure = error.what();
    }
    progress.Message(TailWarning(input, failure));
    return {};
}

}
