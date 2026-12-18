#ifndef RELINKER_CODEINSTRUCTIONCOLLECTOR_HPP
#define RELINKER_CODEINSTRUCTIONCOLLECTOR_HPP

#include <domain/Types.hpp>
#include <cstddef>
#include <set>
#include <functional>
#include <string_view>
#include <vector>

namespace Relinker {

class CodeInstructionCollector {
public:
    using InstructionVisitor = std::function<void(const Domain::ProgramHeader&, Domain::VirtualAddress, std::size_t, bool)>;

    std::vector<Domain::VirtualAddress> Collect(const std::vector<std::uint8_t>& bytes, const std::vector<Domain::ProgramHeader>& headers, const std::function<void(std::uint64_t, std::uint64_t)>& progress = {}, std::set<Domain::VirtualAddress>* entryRoots = nullptr, const std::function<void(std::string_view)>& message = {}, bool functionSymbolRoots = false) const;

    void CollectEach(const std::vector<std::uint8_t>& bytes, const std::vector<Domain::ProgramHeader>& headers, const InstructionVisitor& visitor, const std::function<void(std::uint64_t, std::uint64_t)>& progress = {}, std::vector<Domain::VirtualAddress>* entryRoots = nullptr, const std::function<void(std::string_view)>& message = {}, bool functionSymbolRoots = false) const;
};

}

#endif
