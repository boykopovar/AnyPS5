#ifndef RELINKER_CODEINSTRUCTIONCOLLECTOR_HPP
#define RELINKER_CODEINSTRUCTIONCOLLECTOR_HPP

#include <domain/Types.hpp>
#include <set>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace Relinker {

struct TailCodeException : Domain::RelinkerException {
    using RelinkerException::RelinkerException;

    [[nodiscard]] std::string Describe() const;
};

class CodeInstructionCollector {
public:
    std::vector<Domain::VirtualAddress> Collect(const std::vector<std::uint8_t>& bytes, const std::vector<Domain::ProgramHeader>& headers, const std::function<void(std::uint64_t, std::uint64_t)>& progress = {}, std::set<Domain::VirtualAddress>* entryRoots = nullptr, const std::function<void(std::string_view)>& message = {}, bool functionSymbolRoots = false, const std::vector<Domain::VirtualAddress>& tailEntries = {}, std::vector<Domain::CodeRange>* tailRanges = nullptr) const;
};

}

#endif
