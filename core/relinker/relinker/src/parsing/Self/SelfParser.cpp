#include <relinker/parsing/Self/SelfParser.hpp>
#include <elfpatcher/general/ElfConstants.hpp>
#include <algorithm>
#include <bit>
#include <cstring>

namespace Relinker::Self {

using namespace Elfpatcher;

namespace {

template<typename T>
T Read(Bytes data, std::size_t at) {
    T value;
    std::memcpy(&value, data.data() + at, sizeof(value));
    return value;
}

Image ParseInner(Bytes data, std::size_t inner, std::size_t& remaining) {
    const auto elf = data.subspan(inner);
    if (elf.size() < HeaderSize) throw RelinkerException("Truncated inner ELF header");
    if (elf[4] != 2 || elf[5] != 1 || elf[6] != 1 || Read<std::uint32_t>(elf, 20) != 1 ||
        Read<std::uint16_t>(elf, 18) != 62 || Read<std::uint16_t>(elf, 52) != HeaderSize)
        throw RelinkerException("Invalid inner ELF header");
    Image image;
    image.Inner = inner;
    image.Table = Read<std::uint64_t>(elf, 32);
    const auto count = Read<std::uint16_t>(elf, 56);
    if (!count || Read<std::uint16_t>(elf, 54) != EntrySize || image.Table < HeaderSize ||
        !Fits(image.Table, count * EntrySize, elf.size()))
        throw RelinkerException("Invalid inner ELF program header table");
    if (count > remaining) {
        remaining = 0;
        throw RelinkerException("SELF program header search limit exceeded");
    }
    remaining -= count;
    static_assert(sizeof(ProgramHeader) == EntrySize);
    for (std::size_t i = 0; i < count; ++i) {
        auto& segment = image.Segments.emplace_back();
        static_cast<ProgramHeader&>(segment) = Read<ProgramHeader>(elf, image.Table + i * EntrySize);
        if (segment.Type == PT_NULL) {
            segment = {};
            continue;
        }
        segment.Source = segment.Offset;
        if (segment.Alignment && !std::has_single_bit(segment.Alignment))
            throw RelinkerException("Invalid SELF segment alignment");
        if (segment.Type == PT_LOAD || segment.Type == PT_TLS) {
            if (segment.FileSize > segment.MemorySize ||
                (segment.MemorySize && segment.MemorySize - 1 > UINT64_MAX - segment.MappedAddress))
                throw RelinkerException("Invalid SELF segment memory range");
            if (segment.Type == PT_TLS && (segment.Alignment > 8192 || segment.MemorySize > 0x7fff0000))
                throw RelinkerException("Invalid SELF TLS segment");
        }
    }
    return image;
}

Image FindInner(Bytes data) {
    constexpr std::uint8_t magic[] = {0x7f, 'E', 'L', 'F'};
    std::string firstError;
    std::size_t remaining = 4 * 65536;
    auto cursor = data.begin();
    while ((cursor = std::search(cursor, data.end(), std::begin(magic), std::end(magic))) != data.end()) {
        if (!remaining) throw RelinkerException("SELF program header search limit exceeded");
        --remaining;
        try {
            return ParseInner(data, cursor - data.begin(), remaining);
        } catch (const RelinkerException& error) {
            if (!remaining) throw;
            if (firstError.empty()) firstError = error.what();
        }
        ++cursor;
    }
    throw RelinkerException(firstError.empty() ? "SELF container has no inner ELF header" : firstError);
}

}

bool IsSelf(Bytes data) {
    if (data.size() < 4) return false;
    const auto magic = Read<std::uint32_t>(data, 0);
    return magic == 0x1d3d154f || magic == 0xeef51454;
}

Image ParseSelf(Bytes data) {
    if (!IsSelf(data) || data.size() < HeaderArea) throw RelinkerException("Invalid or truncated SELF header");
    auto image = FindInner(data);
    bool loadSeen = false;
    for (std::size_t i = 0; i < image.Segments.size(); ++i) {
        const auto& segment = image.Segments[i];
        if (segment.Type == PT_LOAD) loadSeen = true;
        if (segment.Type != PT_PHDR) continue;
        const auto bytes = image.Segments.size() * EntrySize;
        if (image.Phdr || loadSeen || segment.FileSize < bytes || segment.MemorySize < bytes)
            throw RelinkerException("Invalid SELF PT_PHDR");
        image.Phdr = i;
    }
    for (std::size_t at = 0x40; at < HeaderArea; at += 0x20) {
        const auto source = Read<std::uint64_t>(data, at + 8);
        const auto size = Read<std::uint64_t>(data, at + 16);
        if (!size || size != Read<std::uint64_t>(data, at + 24) || size > data.size() ||
            source < 0x350 || source >= data.size() || source % 16) break;
        image.Records.push_back({Read<std::uint64_t>(data, at), source, size});
    }
    return image;
}

}
