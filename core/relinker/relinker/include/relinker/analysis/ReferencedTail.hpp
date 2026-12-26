#ifndef RELINKER_ANALYSIS_REFERENCEDTAIL_HPP
#define RELINKER_ANALYSIS_REFERENCEDTAIL_HPP

#include <codegen/CodegenException.hpp>
#include <domain/IProgress.hpp>
#include <relinker/analysis/SdkSyscallRoutes.hpp>
#include <relinker/domain/ISyscallScanner.hpp>
#include <relinker/domain/RelinkResult.hpp>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Relinker {

struct ReferencedTail {
    std::vector<RelinkPatch> Patches;
    std::optional<std::vector<VirtualAddress>> Continuations;
    std::vector<VirtualAddress> RouteSlots;
};

using RouteSlotLookup = std::function<std::optional<VirtualAddress>(const SdkSyscallRoute& route, VirtualAddress rip)>;

std::string DescribeFailure(const RelinkerException& error);
std::string TailWarning(std::string_view input, const std::string& failure);

ReferencedTail ScanReferencedTail(ISyscallScanner& scanner, Domain::IProgress& progress, const std::vector<std::uint8_t>& bytes, const std::vector<ProgramHeader>& headers, std::string_view input, const RouteSlotLookup& findRouteSlot);

template <typename Write>
std::vector<std::uint8_t> WriteWithReferencedTail(Domain::SysVDynamicSection& dynamic, const std::string_view input, const std::function<void(std::string_view)>& message, const Write& write) {
    if (!dynamic.TailEntries) return write(message);
    std::vector<std::string> messages;
    std::string failure;
    try {
        auto output = write([&](std::string_view text) { messages.emplace_back(text); });
        for (const auto& text : messages) message(text);
        return output;
    } catch (const RelinkerException& error) {
        failure = DescribeFailure(error);
    } catch (const Codegen::CodegenException& error) {
        failure = error.what();
    }
    dynamic.TailEntries.reset();
    auto output = write(message);
    message(TailWarning(input, failure));
    return output;
}

}

#endif
