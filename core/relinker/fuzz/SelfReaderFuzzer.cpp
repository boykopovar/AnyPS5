#include <elfpatcher/general/ElfConstants.hpp>
#include <relinker/parsing/ElfReader.hpp>
#include <relinker/parsing/Self/SelfReader.hpp>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <optional>
#include <span>
#include <utility>
#include <vector>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    const std::span<const std::uint8_t> input(data, size);
    if (!Relinker::SelfReader::IsSelf(input)) return 0;
    std::optional<std::size_t> measured;
    std::optional<std::vector<std::uint8_t>> unwrapped;
    try {
        measured = Relinker::SelfReader::Measure(input);
    } catch (const std::exception&) {
    }
    try {
        unwrapped = Relinker::SelfReader::Unwrap(input);
    } catch (const std::exception&) {
    }
    if (measured.has_value() != unwrapped.has_value() || (measured && *measured != unwrapped->size())) std::abort();
    if (!unwrapped) return 0;
    const Relinker::ElfReader reader(std::move(*unwrapped));
    reader.ReadHeader();
    std::vector<Domain::ProgramHeader> programs;
    try {
        programs = reader.ReadProgramHeaders();
    } catch (const std::exception&) {
        return 0;
    }
    for (const auto& program : programs) {
        if (program.Type != Elfpatcher::PT_LOAD || program.FileSize == 0) continue;
        if (program.Alignment > 1 && (program.Offset - program.MappedAddress) % program.Alignment != 0) std::abort();
        reader.ReadSegment(program);
    }
    return 0;
}
