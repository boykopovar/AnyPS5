#include <relinker/parsing/ElfReader.hpp>
#include <relinker/analysis/UnusedNidFilter/IRelativeRelocationIndex.hpp>
#include <elfpatcher/general/ElfConstants.hpp>
#include <cstdint>
#include <cstring>
#include <functional>
#include <iostream>
#include <initializer_list>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace {

using Bytes = std::vector<std::uint8_t>;

template<typename TValue>
void Write(Bytes& bytes, const std::size_t offset, const TValue value) {
    if (offset > bytes.size() || sizeof(value) > bytes.size() - offset) throw std::runtime_error("Invalid fixture offset");
    std::memcpy(bytes.data() + offset, &value, sizeof(value));
}

Bytes Fixture() {
    Bytes bytes(0x300);
    const std::uint8_t magic[] = {0x7f, 'E', 'L', 'F', 2, 1, 1};
    std::memcpy(bytes.data(), magic, sizeof(magic));
    Write<std::uint16_t>(bytes, 16, 3);
    Write<std::uint16_t>(bytes, 18, 62);
    Write<std::uint32_t>(bytes, 20, 1);
    Write<std::uint64_t>(bytes, 32, 64);
    Write<std::uint64_t>(bytes, 40, 128);
    Write<std::uint16_t>(bytes, 52, 64);
    Write<std::uint16_t>(bytes, 54, 56);
    Write<std::uint16_t>(bytes, 56, 1);
    Write<std::uint16_t>(bytes, 58, 64);
    Write<std::uint16_t>(bytes, 60, 3);
    Write<std::uint16_t>(bytes, 62, 2);
    Write<std::uint32_t>(bytes, 64, 1);
    Write<std::uint64_t>(bytes, 72, 0x240);
    Write<std::uint64_t>(bytes, 80, 0x1000);
    Write<std::uint64_t>(bytes, 96, 32);
    Write<std::uint64_t>(bytes, 104, 64);
    Write<std::uint32_t>(bytes, 192, 1);
    Write<std::uint32_t>(bytes, 196, 1);
    Write<std::uint64_t>(bytes, 216, 0x240);
    Write<std::uint64_t>(bytes, 224, 32);
    Write<std::uint64_t>(bytes, 240, 8);
    Write<std::uint64_t>(bytes, 248, 24);
    Write<std::uint32_t>(bytes, 256, 7);
    Write<std::uint32_t>(bytes, 260, 3);
    Write<std::uint64_t>(bytes, 280, 0x200);
    const char strings[] = "\0.text\0.shstrtab";
    Write<std::uint64_t>(bytes, 288, sizeof(strings));
    std::memcpy(bytes.data() + 0x200, strings, sizeof(strings));
    return bytes;
}

Bytes TlsFixture(const std::uint64_t address, const std::uint64_t fileSize, const std::uint64_t memorySize, const std::uint64_t alignment) {
    auto bytes = Fixture();
    std::memcpy(bytes.data() + 0x260, bytes.data() + 64, 56);
    Write<std::uint64_t>(bytes, 32, 0x260);
    Write<std::uint16_t>(bytes, 56, 2);
    Write<std::uint32_t>(bytes, 0x298, 7);
    Write<std::uint32_t>(bytes, 0x29c, 4);
    Write<std::uint64_t>(bytes, 0x2a0, 0x248);
    Write(bytes, 0x2a8, address);
    Write(bytes, 0x2b0, address);
    Write(bytes, 0x2b8, fileSize);
    Write(bytes, 0x2c0, memorySize);
    Write(bytes, 0x2c8, alignment);
    return bytes;
}

constexpr std::uint32_t PT_SCE_RELA = 0x60000000;
constexpr std::uint32_t PT_SCE_DYNLIBDATA = 0x61000000;
constexpr std::uint32_t PT_SCE_LIBVERSION = 0x6fffff01;

Bytes SonySegmentFixture(const std::uint32_t type, const std::uint64_t offset, const std::uint64_t address, const std::uint64_t fileSize, const std::uint64_t memorySize, const std::uint64_t alignment = 1) {
    auto bytes = Fixture();
    std::memcpy(bytes.data() + 0x260, bytes.data() + 64, 56);
    Write<std::uint64_t>(bytes, 32, 0x260);
    Write<std::uint16_t>(bytes, 56, 2);
    Write<std::uint32_t>(bytes, 0x298, type);
    Write<std::uint32_t>(bytes, 0x29c, 4);
    Write<std::uint64_t>(bytes, 0x2a0, offset);
    Write(bytes, 0x2a8, address);
    Write(bytes, 0x2b0, address);
    Write(bytes, 0x2b8, fileSize);
    Write(bytes, 0x2c0, memorySize);
    Write(bytes, 0x2c8, alignment);
    return bytes;
}

Bytes CoveredRelroFixture(const std::uint64_t offset, const std::uint64_t fileSize, const std::uint64_t memorySize) {
    auto bytes = Fixture();
    Write<std::uint16_t>(bytes, 56, 2);
    Write<std::uint64_t>(bytes, 104, 128);
    Write<std::uint32_t>(bytes, 120, 0x61000010);
    Write<std::uint64_t>(bytes, 128, offset);
    Write<std::uint64_t>(bytes, 136, 0x1000);
    Write<std::uint64_t>(bytes, 144, 0x1000);
    Write<std::uint64_t>(bytes, 152, fileSize);
    Write<std::uint64_t>(bytes, 160, memorySize);
    Write<std::uint64_t>(bytes, 168, 1);
    return bytes;
}

void Require(const bool condition) {
    if (!condition) throw std::runtime_error("Unexpected parsed value");
}

void RejectSections(Bytes bytes, const std::string& expectedMessage = "", const std::uint64_t expectedOffset = std::numeric_limits<std::uint64_t>::max()) {
    try {
        Relinker::ElfReader(std::move(bytes)).ReadSectionHeaders();
    } catch (const Relinker::RelinkerException& error) {
        if (!expectedMessage.empty()) Require(std::string(error.what()).starts_with(expectedMessage));
        if (expectedOffset != std::numeric_limits<std::uint64_t>::max()) Require(error.FailureOffset == expectedOffset);
        return;
    }
    throw std::runtime_error("Invalid section metadata was accepted");
}

void RejectAddress(Bytes bytes, const std::uint64_t address) {
    try {
        Relinker::ElfReader(std::move(bytes)).TranslateVirtualAddress(address);
    } catch (const Relinker::RelinkerException&) {
        return;
    }
    throw std::runtime_error("Invalid file mapping was accepted");
}

void RejectProgramHeaders(Bytes bytes, const std::string& expectedMessage = "", const std::uint64_t expectedOffset = std::numeric_limits<std::uint64_t>::max()) {
    try {
        Relinker::ElfReader(std::move(bytes)).ReadProgramHeaders();
    } catch (const Relinker::RelinkerException& error) {
        if (!expectedMessage.empty()) {
            Require(std::string(error.what()).find(expectedMessage) != std::string::npos);
        }
        if (expectedOffset != std::numeric_limits<std::uint64_t>::max()) {
            Require(error.FailureOffset == expectedOffset);
        }
        return;
    }
    throw std::runtime_error("Invalid program header was accepted");
}


void RejectHeader(Bytes bytes, const std::string& expectedMessage = "", const std::uint64_t expectedOffset = std::numeric_limits<std::uint64_t>::max()) {
    try {
        Relinker::ElfReader(std::move(bytes)).ReadHeader();
    } catch (const Relinker::RelinkerException& error) {
        if (!expectedMessage.empty()) {
            Require(std::string(error.what()).find(expectedMessage) != std::string::npos);
        }
        if (expectedOffset != std::numeric_limits<std::uint64_t>::max()) {
            Require(error.FailureOffset == expectedOffset);
        }
        return;
    }
    throw std::runtime_error("Invalid ELF header was accepted");
}

void RejectMagic(Bytes bytes, const std::string& expectedMessage = "") {
    try {
        Relinker::ElfReader(std::move(bytes)).ValidateMagic();
    } catch (const Relinker::RelinkerException& error) {
        if (!expectedMessage.empty()) {
            Require(std::string(error.what()).find(expectedMessage) != std::string::npos);
        }
        return;
    }
    throw std::runtime_error("Invalid ELF magic was accepted");
}

Bytes DynamicFixture(const std::vector<std::pair<std::int64_t, std::uint64_t>>& tags) {
    Bytes bytes(0x400);
    const std::uint8_t magic[] = {0x7f, 'E', 'L', 'F', 2, 1, 1};
    std::memcpy(bytes.data(), magic, sizeof(magic));
    Write<std::uint16_t>(bytes, 16, 3);
    Write<std::uint16_t>(bytes, 18, 62);
    Write<std::uint32_t>(bytes, 20, 1);
    Write<std::uint64_t>(bytes, 32, 64);
    Write<std::uint16_t>(bytes, 52, 64);
    Write<std::uint16_t>(bytes, 54, 56);
    Write<std::uint16_t>(bytes, 56, 2);
    Write<std::uint32_t>(bytes, 64, 1);
    Write<std::uint64_t>(bytes, 72, 0x200);
    Write<std::uint64_t>(bytes, 80, 0x1000);
    Write<std::uint64_t>(bytes, 96, 0x100);
    Write<std::uint64_t>(bytes, 104, 0x180);
    const std::uint64_t dynamicOffset = 0x200;
    const std::uint64_t dynamicSize = (tags.size() + 1) * 16;
    Write<std::uint32_t>(bytes, 120, 2);
    Write<std::uint64_t>(bytes, 128, dynamicOffset);
    Write<std::uint64_t>(bytes, 136, 0x1000);
    Write<std::uint64_t>(bytes, 152, dynamicSize);
    Write<std::uint64_t>(bytes, 160, dynamicSize);
    for (std::size_t i = 0; i < tags.size(); ++i) {
        Write<std::int64_t>(bytes, dynamicOffset + i * 16, tags[i].first);
        Write<std::uint64_t>(bytes, dynamicOffset + i * 16 + 8, tags[i].second);
    }
    Write<std::int64_t>(bytes, dynamicOffset + tags.size() * 16, 0);
    Write<std::uint64_t>(bytes, dynamicOffset + tags.size() * 16 + 8, 0);
    return bytes;
}

void RejectDynamicTags(Bytes bytes, const Relinker::ProgramHeader& header, const std::string& expectedMessage = "") {
    try {
        Relinker::ElfReader(std::move(bytes)).ReadDynamicTags(header);
    } catch (const Relinker::RelinkerException& error) {
        if (!expectedMessage.empty()) {
            Require(std::string(error.what()).find(expectedMessage) != std::string::npos);
        }
        return;
    }
    throw std::runtime_error("Invalid dynamic segment was accepted");
}

void RejectSegment(const Relinker::ElfReader& reader, const Relinker::ProgramHeader& header) {
    try {
        reader.ReadSegment(header);
    } catch (const Relinker::RelinkerException&) {
        return;
    }
    throw std::runtime_error("Invalid segment offset was accepted");
}

void RejectSegment(Bytes bytes, const Relinker::ProgramHeader& header, const std::string& expectedMessage = "") {
    try {
        Relinker::ElfReader(std::move(bytes)).ReadSegment(header);
    } catch (const Relinker::RelinkerException& error) {
        if (!expectedMessage.empty()) {
            Require(std::string(error.what()).find(expectedMessage) != std::string::npos);
        }
        return;
    }
    throw std::runtime_error("Invalid segment was accepted");
}

void RejectDynamicTagPointer(Bytes bytes, const std::int64_t tagType) {
    try {
        Relinker::ElfReader reader(std::move(bytes));
        const auto programHeaders = reader.ReadProgramHeaders();
        Require(programHeaders.size() >= 2 && programHeaders[1].Type == 2);
        const auto tags = reader.ReadDynamicTags(programHeaders[1]);
        for (const auto& tag : tags) {
            if (tag.Tag == tagType) {
                reader.TranslateVirtualAddress(tag.Value);
                throw std::runtime_error("Invalid dynamic tag pointer was accepted");
            }
        }
        throw std::runtime_error("Target dynamic tag was not found");
    } catch (const Relinker::RelinkerException&) {
        return;
    }
}

void RejectDynamicTagSize(Bytes bytes, const std::int64_t ptrTag, const std::int64_t sizeTag) {
    try {
        Relinker::ElfReader reader(std::move(bytes));
        const auto programHeaders = reader.ReadProgramHeaders();
        Require(programHeaders.size() >= 2 && programHeaders[1].Type == 2);
        const auto tags = reader.ReadDynamicTags(programHeaders[1]);
        std::uint64_t address = 0;
        std::uint64_t size = 0;
        bool hasAddress = false;
        bool hasSize = false;
        for (const auto& tag : tags) {
            if (tag.Tag == ptrTag) {
                address = tag.Value;
                hasAddress = true;
            } else if (tag.Tag == sizeTag) {
                size = tag.Value;
                hasSize = true;
            }
        }
        Require(hasAddress && hasSize);
        const auto offset = reader.TranslateVirtualAddress(address);
        Relinker::ProgramHeader header{};
        header.Offset = offset;
        header.FileSize = size;
        reader.ReadSegment(header);
        throw std::runtime_error("Invalid dynamic table size was accepted");
    } catch (const Relinker::RelinkerException&) {
        return;
    }
}

void RejectDynamicRelocations(const Bytes& bytes, const std::string& expectedMessage = "") {
    try {
        Relinker::UnusedNidFilter::BuildRelativeRelocationIndex(bytes);
    } catch (const Relinker::RelinkerException& error) {
        if (!expectedMessage.empty()) {
            Require(std::string(error.what()).find(expectedMessage) != std::string::npos);
        }
        return;
    }
    throw std::runtime_error("Invalid dynamic relocation table was accepted");
}

}


int main() {
    const std::vector<std::pair<std::string, std::function<void()>>> cases = {
        {"load file size exceeds memory size", [] {
            auto bytes = Fixture();
            Write<std::uint64_t>(bytes, 96, 64);
            Write<std::uint64_t>(bytes, 104, 32);
            RejectProgramHeaders(std::move(bytes));
        }},
        {"load file range past end of file", [] {
            auto bytes = Fixture();
            Write<std::uint64_t>(bytes, 96, 0xd0);
            Write<std::uint64_t>(bytes, 104, 0xd0);
            RejectProgramHeaders(std::move(bytes));
        }},
        {"load address range overflow", [] {
            auto bytes = Fixture();
            Write<std::uint64_t>(bytes, 80, std::numeric_limits<std::uint64_t>::max() - 31);
            Write<std::uint64_t>(bytes, 104, 64);
            RejectProgramHeaders(std::move(bytes), "PT_LOAD address range overflow", std::numeric_limits<std::uint64_t>::max() - 31);
        }},
        {"load address range ending at UINT64_MAX", [] {
            auto bytes = Fixture();
            Write<std::uint64_t>(bytes, 80, std::numeric_limits<std::uint64_t>::max() - 64);
            Write<std::uint64_t>(bytes, 104, 64);
            const auto headers = Relinker::ElfReader(std::move(bytes)).ReadProgramHeaders();
            Require(headers.size() == 1 && headers[0].MappedAddress == std::numeric_limits<std::uint64_t>::max() - 64);
        }},
        {"uncovered SCE RELRO address range overflow before PT_LOAD conversion", [] {
            auto bytes = Fixture();
            Write<std::uint32_t>(bytes, 64, 0x61000010);
            Write<std::uint64_t>(bytes, 80, std::numeric_limits<std::uint64_t>::max() - 31);
            Write<std::uint64_t>(bytes, 104, 64);
            RejectProgramHeaders(std::move(bytes), "PT_SCE_RELRO address range overflow", std::numeric_limits<std::uint64_t>::max() - 31);
        }},
        {"load and uncovered SCE RELRO ending at end of file", [] {
            for (const std::uint32_t type : {1u, 0x61000010u}) {
                auto bytes = Fixture();
                Write<std::uint32_t>(bytes, 64, type);
                Write<std::uint64_t>(bytes, 96, 0xc0);
                Write<std::uint64_t>(bytes, 104, 0xc0);
                const auto headers = Relinker::ElfReader(std::move(bytes)).ReadProgramHeaders();
                const bool isUncoveredRelro = type == 0x61000010u;
                Require(headers.size() == (isUncoveredRelro ? 2u : 1u) && headers[0].Offset + headers[0].FileSize == 0x300);
                if (isUncoveredRelro) Require(headers[1].Type == 0x6474e552 && headers[1].Flags == 4);
            }
        }},
        {"uncovered SCE RELRO file size exceeds memory size", [] {
            auto bytes = Fixture();
            Write<std::uint32_t>(bytes, 64, 0x61000010);
            Write<std::uint64_t>(bytes, 96, 64);
            Write<std::uint64_t>(bytes, 104, 32);
            RejectProgramHeaders(std::move(bytes));
        }},
        {"uncovered SCE RELRO file range past end of file", [] {
            auto bytes = Fixture();
            Write<std::uint32_t>(bytes, 64, 0x61000010);
            Write<std::uint64_t>(bytes, 96, 0xd0);
            Write<std::uint64_t>(bytes, 104, 0xd0);
            RejectProgramHeaders(std::move(bytes));
        }},
        {"load and uncovered SCE RELRO alignment is not a power of two", [] {
            constexpr std::uint64_t alignments[] = {3, 0x7fffffff, 0xfffffffffffffffb};
            for (const std::uint32_t type : {1u, 0x61000010u}) {
                for (const std::uint64_t alignment : alignments) {
                    auto bytes = Fixture();
                    Write<std::uint32_t>(bytes, 64, type);
                    Write<std::uint64_t>(bytes, 112, alignment);
                    RejectProgramHeaders(std::move(bytes));
                }
            }
        }},
        {"load and uncovered SCE RELRO alignment of zero, one or a power of two", [] {
            constexpr std::uint64_t alignments[] = {0, 1, 2, 8, 0x4000};
            for (const std::uint32_t type : {1u, 0x61000010u}) {
                for (const std::uint64_t alignment : alignments) {
                    auto bytes = Fixture();
                    Write<std::uint32_t>(bytes, 64, type);
                    Write<std::uint64_t>(bytes, 112, alignment);
                    const auto headers = Relinker::ElfReader(std::move(bytes)).ReadProgramHeaders();
                    Require(headers.size() == (type == 0x61000010u ? 2u : 1u) && headers[0].Type == 1 && headers[0].Alignment == alignment);
                }
            }
        }},
        {"covered SCE RELRO file size exceeds memory size", [] {
            RejectProgramHeaders(CoveredRelroFixture(0x240, 64, 32));
        }},
        {"covered SCE RELRO file range past end of file", [] {
            RejectProgramHeaders(CoveredRelroFixture(0x2f0, 64, 64));
        }},
        {"TLS image inside load memory and empty TLS placeholders", [] {
            for (const auto& [address, fileSize, memorySize, alignment] : {std::tuple<std::uint64_t, std::uint64_t, std::uint64_t, std::uint64_t>{0x1008, 8, 16, 8}, {0x1030, 16, 16, 16}, {0x9000, 0, 0, 0}, {0x9000, 0, 16, 16}}) {
                const auto headers = Relinker::ElfReader(TlsFixture(address, fileSize, memorySize, alignment)).ReadProgramHeaders();
                Require(headers.size() == 2 && headers[1].Type == 7 && headers[1].MappedAddress == address);
            }
        }},
        {"TLS image inside uncovered SCE RELRO", [] {
            auto bytes = TlsFixture(0x1008, 8, 16, 8);
            Write<std::uint32_t>(bytes, 0x260, 0x61000010);
            const auto headers = Relinker::ElfReader(std::move(bytes)).ReadProgramHeaders();
            Require(headers.size() == 3 && headers[0].Type == 1 && headers[1].Type == 7 && headers[1].MappedAddress == 0x1008 && headers[2].Type == 0x6474e552);
        }},
        {"TLS image ending at end of file", [] {
            auto bytes = TlsFixture(0x1008, 8, 16, 8);
            Write<std::uint64_t>(bytes, 0x2a0, 0x2f8);
            const auto headers = Relinker::ElfReader(std::move(bytes)).ReadProgramHeaders();
            Require(headers.size() == 2 && headers[1].Offset + headers[1].FileSize == 0x300);
        }},
        {"empty TLS image beyond end of file", [] {
            constexpr std::uint64_t offsets[] = {0x300, 0x301, std::numeric_limits<std::uint64_t>::max()};
            for (const std::uint64_t offset : offsets) {
                auto bytes = TlsFixture(0x9000, 0, 16, 16);
                Write(bytes, 0x2a0, offset);
                const auto headers = Relinker::ElfReader(std::move(bytes)).ReadProgramHeaders();
                Require(headers.size() == 2 && headers[1].Offset == offset && headers[1].FileSize == 0);
            }
        }},
        {"TLS file range past end of file", [] {
            constexpr std::uint64_t offsets[] = {0x2f9, 0x300, 0x301, std::numeric_limits<std::uint64_t>::max() - 3, std::numeric_limits<std::uint64_t>::max()};
            for (const std::uint64_t offset : offsets) {
                auto bytes = TlsFixture(0x1008, 8, 16, 1);
                Write(bytes, 0x2a0, offset);
                RejectProgramHeaders(std::move(bytes));
            }
        }},
        {"TLS image outside load memory", [] {
            constexpr std::uint64_t addresses[] = {0x0ff8, 0x103c, 0x2000, std::numeric_limits<std::uint64_t>::max() - 3};
            for (const std::uint64_t address : addresses) {
                RejectProgramHeaders(TlsFixture(address, 8, 8, 1));
            }
        }},
        {"TLS file size exceeds memory size", [] {
            RejectProgramHeaders(TlsFixture(0x1008, 16, 8, 8));
        }},
        {"TLS alignment is not a power of two", [] {
            RejectProgramHeaders(TlsFixture(0x1008, 8, 8, 3));
        }},
        {"second TLS segment", [] {
            auto bytes = TlsFixture(0x1008, 8, 16, 8);
            bytes.resize(0x308);
            std::memcpy(bytes.data() + 0x2d0, bytes.data() + 0x298, 56);
            Write<std::uint16_t>(bytes, 56, 3);
            RejectProgramHeaders(std::move(bytes));
        }},
        {"program header table out of bounds", [] {
            for (const std::uint64_t offset : {std::uint64_t{0x300}, std::uint64_t{0x300} - 55, std::numeric_limits<std::uint64_t>::max() - 31}) {
                auto bytes = Fixture();
                Write(bytes, 32, offset);
                RejectProgramHeaders(std::move(bytes), "FileByteOffset out of bounds", offset == std::uint64_t{0x300} - 55 ? offset : std::numeric_limits<std::uint64_t>::max());
            }
            auto truncated = Fixture();
            truncated.resize(64 + 56 - 1);
            RejectProgramHeaders(std::move(truncated), "FileByteOffset out of bounds", 0x40);
            auto precedence = Fixture();
            Write<std::uint16_t>(precedence, 56, 20);
            Write<std::uint64_t>(precedence, 0x40 + 0x20, 0x200);
            Write<std::uint64_t>(precedence, 0x40 + 0x28, 0x100);
            RejectProgramHeaders(std::move(precedence), "FileByteOffset out of bounds", 0x40);
            auto zeroHeadersOobOffset = Fixture();
            Write<std::uint16_t>(zeroHeadersOobOffset, 56, 0);
            Write<std::uint64_t>(zeroHeadersOobOffset, 32, std::numeric_limits<std::uint64_t>::max());
            RejectProgramHeaders(std::move(zeroHeadersOobOffset), "FileByteOffset out of bounds", std::numeric_limits<std::uint64_t>::max());
        }},
        {"extended program header count", [] {
            auto largest = Fixture();
            largest.resize(64 + std::size_t{0xfffe} * 56);
            Write<std::uint16_t>(largest, 56, 0xfffe);
            const auto headers = Relinker::ElfReader(std::move(largest)).ReadProgramHeaders();
            Require(headers.size() == 0xfffe && headers[0].Type == 1 && headers.back().Type == 0);
            auto extended = Fixture();
            extended.resize(64 + std::size_t{0xffff} * 56);
            Write<std::uint16_t>(extended, 56, 0xffff);
            RejectProgramHeaders(std::move(extended), "Extended program header counts are not supported", 0x38);
            auto truncated = Fixture();
            Write<std::uint16_t>(truncated, 56, 0xffff);
            RejectProgramHeaders(std::move(truncated), "FileByteOffset out of bounds", 0x40);
        }},
        {"section entry size field", [] {
            const auto sections = Relinker::ElfReader(Fixture()).ReadSectionHeaders();
            Require(sections.size() == 3 && sections[1].Name == ".text" && sections[1].Alignment == 8 && sections[1].EntrySize == 24);
        }},
        {"section header alignment is not a power of two", [] {
            for (const std::uint64_t align : {3ULL, 5ULL, 7ULL, 0x3000ULL, 0xfffffffffffffffbULL}) {
                auto bytes = Fixture();
                Write<std::uint64_t>(bytes, 240, align);
                RejectSections(std::move(bytes));
            }
        }},
        {"section header alignment zero and one", [] {
            for (const std::uint64_t align : {0ULL, 1ULL}) {
                auto bytes = Fixture();
                Write<std::uint64_t>(bytes, 240, align);
                const auto sections = Relinker::ElfReader(std::move(bytes)).ReadSectionHeaders();
                Require(sections.size() == 3 && sections[1].Alignment == align);
            }
        }},
        {"non-first SHT_NULL section header odd alignment accepted", [] {
            auto bytes = Fixture();
            Write<std::uint32_t>(bytes, 196, 0);
            Write<std::uint64_t>(bytes, 240, 3);
            const auto sections = Relinker::ElfReader(std::move(bytes)).ReadSectionHeaders();
            Require(sections.size() == 3 && sections[1].Type == 0 && sections[1].Alignment == 3);
        }},
        {"SHT_NULL section names are ignored", [] {
            for (const std::size_t offset : {128u, 192u}) {
                auto bytes = Fixture();
                Write<std::uint32_t>(bytes, offset, std::numeric_limits<std::uint32_t>::max());
                Write<std::uint32_t>(bytes, offset + 4, 0);
                const auto sections = Relinker::ElfReader(std::move(bytes)).ReadSectionHeaders();
                Require(sections.size() == 3 && sections[(offset - 128) / 64].Name.empty());
            }
        }},
        {"SHT_SYMTAB section entry size mismatch", [] {
            for (const std::uint64_t entrySize : {0ULL, 1ULL, 16ULL, 20ULL, 23ULL, 25ULL, 32ULL, 64ULL, 0xffffffffffffffffULL}) {
                auto bytes = Fixture();
                Write<std::uint32_t>(bytes, 196, 2);
                Write<std::uint64_t>(bytes, 248, entrySize);
                RejectSections(std::move(bytes));
            }
        }},
        {"SHT_SYMTAB section entry size valid", [] {
            auto bytes = Fixture();
            Write<std::uint32_t>(bytes, 196, 2);
            Write<std::uint64_t>(bytes, 248, 24);
            const auto sections = Relinker::ElfReader(std::move(bytes)).ReadSectionHeaders();
            Require(sections.size() == 3 && sections[1].Type == 2 && sections[1].EntrySize == 24);
        }},
        {"section header stride", [] {
            for (const std::uint16_t stride : {0, 56, 65}) {
                auto bytes = Fixture();
                Write(bytes, 58, stride);
                RejectSections(std::move(bytes));
            }
        }},
        {"section name table index", [] {
            for (const std::uint16_t index : {std::uint16_t{3}, std::uint16_t{4}, std::uint16_t{0xff00}}) {
                auto bytes = Fixture();
                Write<std::uint16_t>(bytes, 62, index);
                RejectSections(std::move(bytes), "Section header string table index out of bounds", 0x3e);
            }
            for (const std::uint16_t index : {std::uint16_t{1}, std::uint16_t{0xff00}}) {
                auto zeroSections = Fixture();
                Write<std::uint16_t>(zeroSections, 60, 0);
                Write<std::uint16_t>(zeroSections, 62, index);
                RejectSections(std::move(zeroSections), "Section header string table index out of bounds", 0x3e);
            }
        }},
        {"extended section header count and name table index", [] {
            auto extended = Fixture();
            Write<std::uint16_t>(extended, 60, 0);
            Write<std::uint64_t>(extended, 160, 3);
            auto sections = Relinker::ElfReader(extended).ReadSectionHeaders();
            Require(sections.size() == 3 && sections[1].Name == ".text" && sections[2].Name == ".shstrtab");
            Write<std::uint16_t>(extended, 62, 0xffff);
            Write<std::uint32_t>(extended, 168, 2);
            sections = Relinker::ElfReader(extended).ReadSectionHeaders();
            Require(sections.size() == 3 && sections[0].SectionSize == 3 && sections[0].Link == 2 && sections[1].Name == ".text");
            auto extendedIndex = Fixture();
            Write<std::uint16_t>(extendedIndex, 62, 0xffff);
            Write<std::uint32_t>(extendedIndex, 168, 2);
            sections = Relinker::ElfReader(std::move(extendedIndex)).ReadSectionHeaders();
            Require(sections.size() == 3 && sections[2].Name == ".shstrtab");
            auto empty = Fixture();
            Write<std::uint16_t>(empty, 60, 0);
            Write<std::uint16_t>(empty, 62, 0);
            Require(Relinker::ElfReader(std::move(empty)).ReadSectionHeaders().empty());
            auto symbols = Fixture();
            Write<std::uint16_t>(symbols, 60, 0);
            Write<std::uint64_t>(symbols, 160, 3);
            Write<std::uint32_t>(symbols, 196, 11);
            Write<std::uint64_t>(symbols, 224, 48);
            Write<std::uint64_t>(symbols, 248, 24);
            Require(Relinker::ElfReader(std::move(symbols)).ReadDynamicSymbolCount(0x240, 1) == 2);
        }},
        {"dynamic symbol count does not resolve section names", [] {
            auto symbols = Fixture();
            Write<std::uint16_t>(symbols, 60, 0);
            Write<std::uint64_t>(symbols, 160, 3);
            Write<std::uint32_t>(symbols, 192, 0xffff);
            Write<std::uint32_t>(symbols, 196, 11);
            Write<std::uint64_t>(symbols, 224, 48);
            Write<std::uint64_t>(symbols, 248, 24);
            RejectSections(symbols, "Section name offset out of bounds", 0xffff);
            Require(Relinker::ElfReader(symbols).ReadDynamicSymbolCount(0x240, 1) == 2);
            Write<std::uint32_t>(symbols, 232, 3);
            try {
                Relinker::ElfReader(std::move(symbols)).ReadDynamicSymbolCount(0x240, 1);
            } catch (const Relinker::RelinkerException& error) {
                Require(std::string(error.what()) == "Section link index out of bounds" && error.FailureOffset == 232);
                return;
            }
            throw std::runtime_error("Invalid section metadata was accepted");
        }},
        {"extended section header count and name table index bounds", [] {
            for (const std::uint64_t count : {std::uint64_t{0x300 / 64 - 1}, std::uint64_t{0x300 / 64 + 1}, std::numeric_limits<std::uint64_t>::max()}) {
                auto bytes = Fixture();
                Write<std::uint16_t>(bytes, 60, 0);
                Write<std::uint64_t>(bytes, 160, count);
                RejectSections(std::move(bytes), "Section header table out of bounds", 128);
            }
            auto pastEnd = Fixture();
            Write<std::uint16_t>(pastEnd, 60, 0);
            Write<std::uint64_t>(pastEnd, 40, 0x300 - 63);
            RejectSections(std::move(pastEnd), "Section header table out of bounds", 0x300 - 63);
            auto stride = Fixture();
            Write<std::uint16_t>(stride, 60, 0);
            Write<std::uint16_t>(stride, 58, 56);
            RejectSections(std::move(stride), "Invalid ELF section header entry size: expected 64 bytes", 0x3a);
            for (const std::uint32_t link : {std::uint32_t{3}, std::numeric_limits<std::uint32_t>::max()}) {
                auto bytes = Fixture();
                Write<std::uint16_t>(bytes, 62, 0xffff);
                Write<std::uint32_t>(bytes, 168, link);
                RejectSections(std::move(bytes), "Section header string table index out of bounds", 0x3e);
            }
            auto noTable = Fixture();
            Write<std::uint16_t>(noTable, 60, 0);
            Write<std::uint64_t>(noTable, 40, 0);
            Write<std::uint16_t>(noTable, 62, 0xffff);
            RejectSections(std::move(noTable), "Section header string table index out of bounds", 0x3e);
        }},
        {"section name table type", [] {
            auto bytes = Fixture();
            Write<std::uint32_t>(bytes, 260, 1);
            RejectSections(std::move(bytes));
        }},
        {"section name table missing initial null", [] {
            auto bytes = Fixture();
            bytes[0x200] = 'X';
            RejectSections(std::move(bytes), "Section name string table must begin and end with a null byte");
        }},
        {"section name table missing final null outside referenced names", [] {
            auto bytes = Fixture();
            Write<std::uint32_t>(bytes, 256, 1);
            bytes[0x210] = 'X';
            RejectSections(std::move(bytes), "Section name string table must begin and end with a null byte");
        }},
        {"one-byte section name table", [] {
            auto bytes = Fixture();
            Write<std::uint64_t>(bytes, 288, 1);
            Write<std::uint32_t>(bytes, 192, 0);
            Write<std::uint32_t>(bytes, 256, 0);
            const auto sections = Relinker::ElfReader(std::move(bytes)).ReadSectionHeaders();
            Require(sections.size() == 3 && sections[0].Name.empty()
                && sections[1].Name.empty() && sections[2].Name.empty());
        }},
        {"section name table range", [] {
            auto bytes = Fixture();
            Write<std::uint64_t>(bytes, 288, 0x200);
            RejectSections(std::move(bytes));
        }},
        {"section name offset", [] {
            auto bytes = Fixture();
            Write<std::uint32_t>(bytes, 192, 64);
            bytes[0x240] = 'X';
            RejectSections(std::move(bytes));
        }},
        {"section name terminator", [] {
            auto bytes = Fixture();
            Write<std::uint64_t>(bytes, 288, 5);
            RejectSections(std::move(bytes));
        }},
        {"section header table truncation", [] {
            auto bytes = Fixture();
            Write<std::uint16_t>(bytes, 62, 0);
            bytes.resize(128 + 3 * 64 - 1);
            RejectSections(std::move(bytes));
        }},
        {"section file range past end of file", [] {
            auto bytes = Fixture();
            Write<std::uint64_t>(bytes, 216, 0x2f0);
            RejectSections(std::move(bytes));
        }},
        {"section file range offset overflow", [] {
            auto bytes = Fixture();
            Write<std::uint64_t>(bytes, 216, std::numeric_limits<std::uint64_t>::max() - 15);
            RejectSections(std::move(bytes));
        }},
        {"section ending at end of file", [] {
            auto bytes = Fixture();
            Write<std::uint64_t>(bytes, 216, 0x2e0);
            Write<std::uint64_t>(bytes, 224, 32);
            const auto sections = Relinker::ElfReader(std::move(bytes)).ReadSectionHeaders();
            Require(sections.size() == 3 && sections[1].Offset + sections[1].SectionSize == 0x300);
        }},
        {"unbacked SHT_NOBITS section with range past end of file", [] {
            auto bytes = Fixture();
            Write<std::uint32_t>(bytes, 196, 8);
            Write<std::uint64_t>(bytes, 216, 0x2f0);
            Write<std::uint64_t>(bytes, 224, 0x1000);
            const auto sections = Relinker::ElfReader(std::move(bytes)).ReadSectionHeaders();
            Require(sections.size() == 3 && sections[1].Type == 8);
        }},
        {"empty section beyond end of file", [] {
            constexpr std::uint64_t offsets[] = {0x300, 0x301, std::numeric_limits<std::uint64_t>::max()};
            for (const std::uint64_t offset : offsets) {
                auto bytes = Fixture();
                Write<std::uint64_t>(bytes, 216, offset);
                Write<std::uint64_t>(bytes, 224, 0);
                const auto sections = Relinker::ElfReader(std::move(bytes)).ReadSectionHeaders();
                Require(sections.size() == 3 && sections[1].Offset == offset && sections[1].SectionSize == 0);
            }
        }},
        {"translation program header stride", [] {
            for (const std::uint16_t stride : {0, 48, 64}) {
                auto bytes = Fixture();
                Write(bytes, 54, stride);
                RejectAddress(std::move(bytes), 0x1008);
            }
        }},
        {"translation virtual boundary", [] {
            auto bytes = Fixture();
            const auto start = std::numeric_limits<std::uint64_t>::max() - 64;
            Write(bytes, 80, start);
            Require(Relinker::ElfReader(std::move(bytes)).TranslateVirtualAddress(start + 16) == 0x250);
        }},
        {"translation overflowing file offset", [] {
            auto bytes = Fixture();
            Write<std::uint64_t>(bytes, 72, std::numeric_limits<std::uint64_t>::max() - 3);
            RejectAddress(std::move(bytes), 0x1008);
        }},
        {"translation file mapping range", [] {
            auto bytes = Fixture();
            Write<std::uint64_t>(bytes, 72, 0x2f0);
            RejectAddress(std::move(bytes), 0x1008);
        }},
        {"empty and absent name tables", [] {
            auto bytes = Fixture();
            Write<std::uint16_t>(bytes, 62, 0);
            const auto unnamed = Relinker::ElfReader(bytes).ReadSectionHeaders();
            Require(unnamed.size() == 3 && unnamed[1].Name.empty());
            Write<std::uint16_t>(bytes, 62, 2);
            Write<std::uint64_t>(bytes, 288, 0);
            Write<std::uint32_t>(bytes, 192, 0);
            Write<std::uint32_t>(bytes, 256, 0);
            const auto empty = Relinker::ElfReader(std::move(bytes)).ReadSectionHeaders();
            Require(empty.size() == 3 && empty[1].Name.empty());
        }},
        {"section name at table boundary", [] {
            auto bytes = Fixture();
            Write<std::uint32_t>(bytes, 192, 17);
            RejectSections(std::move(bytes));
        }},
        {"section name table offset overflow", [] {
            auto bytes = Fixture();
            Write<std::uint64_t>(bytes, 280, std::numeric_limits<std::uint64_t>::max() - 3);
            RejectSections(std::move(bytes));
        }},
        {"section table offset overflow", [] {
            auto bytes = Fixture();
            Write<std::uint16_t>(bytes, 62, 0);
            Write<std::uint64_t>(bytes, 40, std::numeric_limits<std::uint64_t>::max() - 31);
            RejectSections(std::move(bytes));
        }},
        {"valid string table suffix and final null", [] {
            auto bytes = Fixture();
            Write<std::uint32_t>(bytes, 192, 2);
            Write<std::uint32_t>(bytes, 256, 16);
            const auto sections = Relinker::ElfReader(std::move(bytes)).ReadSectionHeaders();
            Require(sections[1].Name == "text" && sections[2].Name.empty());
        }},
        {"ELF without section or program tables", [] {
            auto bytes = Fixture();
            Write<std::uint64_t>(bytes, 32, 0);
            Write<std::uint64_t>(bytes, 40, 0);
            Write<std::uint16_t>(bytes, 54, 0);
            Write<std::uint16_t>(bytes, 56, 0);
            Write<std::uint16_t>(bytes, 58, 0);
            Write<std::uint16_t>(bytes, 60, 0);
            Write<std::uint16_t>(bytes, 62, 0);
            const Relinker::ElfReader reader(bytes);
            Require(reader.ReadProgramHeaders().empty() && reader.ReadSectionHeaders().empty());
            RejectAddress(std::move(bytes), 0);
        }},
        {"translation truncated program header table", [] {
            auto bytes = Fixture();
            std::memcpy(bytes.data() + 0x2c8, bytes.data() + 64, 56);
            Write<std::uint64_t>(bytes, 32, 0x2c8);
            Write<std::uint16_t>(bytes, 56, 2);
            RejectAddress(std::move(bytes), 0x1008);
        }},
        {"translation below segment and near virtual maximum", [] {
            RejectAddress(Fixture(), 0x0fff);
            auto bytes = Fixture();
            const auto maximum = std::numeric_limits<std::uint64_t>::max();
            Write(bytes, 80, maximum - 64);
            Require(Relinker::ElfReader(std::move(bytes)).TranslateVirtualAddress(maximum - 33) == 0x25f);
        }},
        {"ordinary translations and zero fill", [] {
            const Relinker::ElfReader reader(Fixture());
            Require(reader.TranslateVirtualAddress(0x1000) == 0x240);
            Require(reader.TranslateVirtualAddress(0x101f) == 0x25f);
            RejectAddress(Fixture(), 0x1020);
        }},
        {"dynamic segment out of bounds", [] {
            for (const auto& [offset, size] : {
                std::pair<std::uint64_t, std::uint64_t>{0x301, 16},
                std::pair<std::uint64_t, std::uint64_t>{0x2f8, 16},
                std::pair<std::uint64_t, std::uint64_t>{std::numeric_limits<std::uint64_t>::max() - 15, 32}
            }) {
                Relinker::ProgramHeader dynamicHeader{};
                dynamicHeader.Offset = offset;
                dynamicHeader.FileSize = size;
                RejectDynamicTags(Fixture(), dynamicHeader, "Dynamic segment out of bounds");
            }
        }},
        {"unterminated dynamic segment", [] {
            auto bytes = Fixture();
            Write<std::uint64_t>(bytes, 0x240, 1);
            Write<std::uint64_t>(bytes, 0x248, 10);
            Write<std::uint64_t>(bytes, 0x250, 2);
            Write<std::uint64_t>(bytes, 0x258, 20);
            Relinker::ProgramHeader unterminated{};
            unterminated.Offset = 0x240;
            unterminated.FileSize = 32;
            RejectDynamicTags(bytes, unterminated, "Unterminated dynamic segment");
            Relinker::ProgramHeader empty{};
            empty.Offset = 0x240;
            empty.FileSize = 8;
            RejectDynamicTags(bytes, empty, "Unterminated dynamic segment");
            Write<std::uint64_t>(bytes, 0x250, 0);
            Write<std::uint64_t>(bytes, 0x258, 0);
            const auto tags = Relinker::ElfReader(std::move(bytes)).ReadDynamicTags(unterminated);
            Require(tags.size() == 1 && tags[0].Tag == 1 && tags[0].Value == 10);
        }},
        {"segment offset out of bounds", [] {
            for (const auto& [offset, size] : {
                std::pair<std::uint64_t, std::uint64_t>{0x301, 0},
                std::pair<std::uint64_t, std::uint64_t>{0x2f8, 16},
                std::pair<std::uint64_t, std::uint64_t>{std::numeric_limits<std::uint64_t>::max() - 15, 32}
            }) {
                Relinker::ProgramHeader header{};
                header.Offset = offset;
                header.FileSize = size;
                RejectSegment(Fixture(), header, "Segment offset out of bounds");
            }
            Relinker::ProgramHeader valid{};
            valid.Offset = 0x240;
            valid.FileSize = 32;
            const auto segment = Relinker::ElfReader(Fixture()).ReadSegment(valid);
            Require(segment.size() == 32);
        }},
        {"DT_SYMTAB pointer bounds", [] {
            constexpr std::uint64_t badPointers[] = {
                0x0fff,
                0x1120,
                0x9000,
                std::numeric_limits<std::uint64_t>::max() - 15,
                std::numeric_limits<std::uint64_t>::max()
            };
            for (const std::uint64_t ptr : badPointers) {
                RejectDynamicTagPointer(DynamicFixture({{Elfpatcher::DT_SYMTAB, ptr}}), Elfpatcher::DT_SYMTAB);
            }
        }},
        {"DT_SYMTAB size bounds", [] {
            constexpr std::uint64_t badSizes[] = {
                0x200,
                0x300,
                std::numeric_limits<std::uint64_t>::max() - 0x100,
                std::numeric_limits<std::uint64_t>::max()
            };
            for (const std::uint64_t sz : badSizes) {
                RejectDynamicTagSize(DynamicFixture({{Elfpatcher::DT_SYMTAB, 0x1050}, {Elfpatcher::DT_OS_SYMTABSZ, sz}}), Elfpatcher::DT_SYMTAB, Elfpatcher::DT_OS_SYMTABSZ);
            }
        }},
        {"DT_HASH pointer bounds", [] {
            constexpr std::uint64_t badPointers[] = {
                0x0fff,
                0x1120,
                0x9000,
                std::numeric_limits<std::uint64_t>::max() - 15,
                std::numeric_limits<std::uint64_t>::max()
            };
            for (const std::uint64_t ptr : badPointers) {
                RejectDynamicTagPointer(DynamicFixture({{Elfpatcher::DT_HASH, ptr}}), Elfpatcher::DT_HASH);
            }
        }},
        {"DT_JMPREL pointer bounds", [] {
            constexpr std::uint64_t badPointers[] = {
                0x0fff,
                0x1120,
                0x9000,
                std::numeric_limits<std::uint64_t>::max() - 15,
                std::numeric_limits<std::uint64_t>::max()
            };
            for (const std::uint64_t ptr : badPointers) {
                RejectDynamicTagPointer(DynamicFixture({{Elfpatcher::DT_JMPREL, ptr}}), Elfpatcher::DT_JMPREL);
            }
        }},
        {"DT_JMPREL and DT_PLTRELSZ size bounds", [] {
            constexpr std::uint64_t badSizes[] = {
                0x200,
                0x300,
                std::numeric_limits<std::uint64_t>::max() - 0x100,
                std::numeric_limits<std::uint64_t>::max()
            };
            for (const std::uint64_t sz : badSizes) {
                RejectDynamicTagSize(DynamicFixture({{Elfpatcher::DT_JMPREL, 0x1050}, {Elfpatcher::DT_PLTRELSZ, sz}}), Elfpatcher::DT_JMPREL, Elfpatcher::DT_PLTRELSZ);
            }
        }},
        {"DT_RELA pointer bounds", [] {
            constexpr std::uint64_t badPointers[] = {
                0x0fff,
                0x1100,
                0x1120,
                0x9000,
                std::numeric_limits<std::uint64_t>::max() - 23,
                std::numeric_limits<std::uint64_t>::max() - 15,
                std::numeric_limits<std::uint64_t>::max()
            };
            for (const std::uint64_t ptr : badPointers) {
                RejectDynamicTagPointer(DynamicFixture({{Elfpatcher::DT_RELA, ptr}}), Elfpatcher::DT_RELA);
            }
        }},
        {"DT_RELA and DT_RELASZ size bounds", [] {
            constexpr std::uint64_t badSizes[] = {
                0x1b1,
                0x200,
                0x300,
                std::numeric_limits<std::uint64_t>::max() - 0x100,
                std::numeric_limits<std::uint64_t>::max()
            };
            for (const std::uint64_t sz : badSizes) {
                RejectDynamicTagSize(DynamicFixture({{Elfpatcher::DT_RELA, 0x1050}, {Elfpatcher::DT_RELASZ, sz}}), Elfpatcher::DT_RELA, Elfpatcher::DT_RELASZ);
            }
        }},
        {"DT_REL pointer bounds", [] {
            constexpr std::uint64_t badPointers[] = {
                0x0fff,
                0x1100,
                0x1120,
                0x9000,
                std::numeric_limits<std::uint64_t>::max() - 15,
                std::numeric_limits<std::uint64_t>::max()
            };
            for (const std::uint64_t ptr : badPointers) {
                RejectDynamicTagPointer(DynamicFixture({{Elfpatcher::DT_REL, ptr}}), Elfpatcher::DT_REL);
            }
        }},
        {"DT_REL and DT_RELSZ size bounds", [] {
            constexpr std::uint64_t badSizes[] = {
                0x1b1,
                0x200,
                0x300,
                std::numeric_limits<std::uint64_t>::max() - 0x100,
                std::numeric_limits<std::uint64_t>::max()
            };
            for (const std::uint64_t sz : badSizes) {
                RejectDynamicTagSize(DynamicFixture({{Elfpatcher::DT_REL, 0x1050}, {Elfpatcher::DT_RELSZ, sz}}), Elfpatcher::DT_REL, Elfpatcher::DT_RELSZ);
            }
        }},
        {"DT_OS_RELA pointer bounds", [] {
            constexpr std::uint64_t badPointers[] = {
                0x0fff,
                0x1100,
                0x1120,
                0x9000,
                std::numeric_limits<std::uint64_t>::max() - 15,
                std::numeric_limits<std::uint64_t>::max()
            };
            for (const std::uint64_t ptr : badPointers) {
                RejectDynamicTagPointer(DynamicFixture({{Elfpatcher::DT_OS_RELA, ptr}}), Elfpatcher::DT_OS_RELA);
            }
        }},
        {"DT_OS_RELA and DT_OS_RELASZ size bounds", [] {
            constexpr std::uint64_t badSizes[] = {
                0x1b1,
                0x200,
                0x300,
                std::numeric_limits<std::uint64_t>::max() - 0x100,
                std::numeric_limits<std::uint64_t>::max()
            };
            for (const std::uint64_t sz : badSizes) {
                RejectDynamicTagSize(DynamicFixture({{Elfpatcher::DT_OS_RELA, 0x1050}, {Elfpatcher::DT_OS_RELASZ, sz}}), Elfpatcher::DT_OS_RELA, Elfpatcher::DT_OS_RELASZ);
            }
        }},
        {"DT_RELR pointer bounds", [] {
            constexpr std::uint64_t badPointers[] = {
                0x0fff,
                0x1100,
                0x1120,
                0x9000,
                std::numeric_limits<std::uint64_t>::max() - 15,
                std::numeric_limits<std::uint64_t>::max()
            };
            for (const std::uint64_t ptr : badPointers) {
                RejectDynamicTagPointer(DynamicFixture({{Elfpatcher::DT_RELR, ptr}}), Elfpatcher::DT_RELR);
            }
        }},
        {"DT_RELR and DT_RELRSZ size bounds", [] {
            constexpr std::uint64_t badSizes[] = {
                0x1b1,
                0x200,
                0x300,
                std::numeric_limits<std::uint64_t>::max() - 0x100,
                std::numeric_limits<std::uint64_t>::max()
            };
            for (const std::uint64_t sz : badSizes) {
                RejectDynamicTagSize(DynamicFixture({{Elfpatcher::DT_RELR, 0x1050}, {Elfpatcher::DT_RELRSZ, sz}}), Elfpatcher::DT_RELR, Elfpatcher::DT_RELRSZ);
            }
        }},
        {"malformed dynamic relocation missing address or size tag", [] {
            RejectDynamicRelocations(DynamicFixture({{Elfpatcher::DT_RELA, 0x1050}}), "Incomplete relocation table metadata");
            RejectDynamicRelocations(DynamicFixture({{Elfpatcher::DT_RELASZ, 24}}), "Incomplete relocation table metadata");
            RejectDynamicRelocations(DynamicFixture({{Elfpatcher::DT_OS_RELA, 0x1050}}), "Incomplete relocation table metadata");
            RejectDynamicRelocations(DynamicFixture({{Elfpatcher::DT_OS_RELASZ, 24}}), "Incomplete relocation table metadata");
            RejectDynamicRelocations(DynamicFixture({{Elfpatcher::DT_RELR, 0x1050}}), "Incomplete DT_RELR metadata");
            RejectDynamicRelocations(DynamicFixture({{Elfpatcher::DT_RELRSZ, 8}}), "Incomplete DT_RELR metadata");
            RejectDynamicRelocations(DynamicFixture({{Elfpatcher::DT_JMPREL, 0x1050}}), "Incomplete PLT relocation table metadata");
            RejectDynamicRelocations(DynamicFixture({{Elfpatcher::DT_PLTRELSZ, 24}}), "Incomplete PLT relocation table metadata");
            RejectDynamicRelocations(DynamicFixture({{Elfpatcher::DT_OS_JMPREL, 0x1050}}), "Incomplete PLT relocation table metadata");
            RejectDynamicRelocations(DynamicFixture({{Elfpatcher::DT_OS_PLTRELSZ, 24}}), "Incomplete PLT relocation table metadata");
        }},
        {"malformed dynamic relocation conflicting duplicate tags", [] {
            RejectDynamicRelocations(DynamicFixture({{Elfpatcher::DT_RELA, 0x1050}, {Elfpatcher::DT_RELA, 0x1060}, {Elfpatcher::DT_RELASZ, 24}}), "Conflicting duplicate DT_RELA tags");
            RejectDynamicRelocations(DynamicFixture({{Elfpatcher::DT_RELA, 0x1050}, {Elfpatcher::DT_RELASZ, 24}, {Elfpatcher::DT_RELASZ, 48}}), "Conflicting duplicate DT_RELASZ tags");
            RejectDynamicRelocations(DynamicFixture({{Elfpatcher::DT_OS_RELA, 0x1050}, {Elfpatcher::DT_OS_RELA, 0x1060}, {Elfpatcher::DT_OS_RELASZ, 24}}), "Conflicting duplicate DT_OS_RELA tags");
            RejectDynamicRelocations(DynamicFixture({{Elfpatcher::DT_OS_RELA, 0x1050}, {Elfpatcher::DT_OS_RELASZ, 24}, {Elfpatcher::DT_OS_RELASZ, 48}}), "Conflicting duplicate DT_OS_RELASZ tags");
            RejectDynamicRelocations(DynamicFixture({{Elfpatcher::DT_RELR, 0x1050}, {Elfpatcher::DT_RELR, 0x1060}, {Elfpatcher::DT_RELRSZ, 8}}), "Conflicting duplicate DT_RELR tags");
            RejectDynamicRelocations(DynamicFixture({{Elfpatcher::DT_RELR, 0x1050}, {Elfpatcher::DT_RELRSZ, 8}, {Elfpatcher::DT_RELRSZ, 16}}), "Conflicting duplicate DT_RELRSZ tags");
            RejectDynamicRelocations(DynamicFixture({{Elfpatcher::DT_JMPREL, 0x1050}, {Elfpatcher::DT_JMPREL, 0x1060}, {Elfpatcher::DT_PLTRELSZ, 24}}), "Conflicting duplicate DT_JMPREL tags");
            RejectDynamicRelocations(DynamicFixture({{Elfpatcher::DT_JMPREL, 0x1050}, {Elfpatcher::DT_PLTRELSZ, 24}, {Elfpatcher::DT_PLTRELSZ, 48}}), "Conflicting duplicate DT_PLTRELSZ tags");
        }},
        {"malformed dynamic relocation ambiguous tag variants", [] {
            RejectDynamicRelocations(DynamicFixture({{Elfpatcher::DT_RELA, 0x1050}, {Elfpatcher::DT_OS_RELA, 0x1050}, {Elfpatcher::DT_RELASZ, 24}}), "Both DT_OS_ and DT_ variants present for DT_RELA");
            RejectDynamicRelocations(DynamicFixture({{Elfpatcher::DT_RELA, 0x1050}, {Elfpatcher::DT_RELASZ, 24}, {Elfpatcher::DT_OS_RELASZ, 24}}), "Both DT_OS_ and DT_ variants present for DT_RELASZ");
            RejectDynamicRelocations(DynamicFixture({{Elfpatcher::DT_JMPREL, 0x1050}, {Elfpatcher::DT_OS_JMPREL, 0x1050}, {Elfpatcher::DT_PLTRELSZ, 24}}), "Both DT_OS_ and DT_ variants present for DT_JMPREL");
            RejectDynamicRelocations(DynamicFixture({{Elfpatcher::DT_JMPREL, 0x1050}, {Elfpatcher::DT_PLTRELSZ, 24}, {Elfpatcher::DT_OS_PLTRELSZ, 24}}), "Both DT_OS_ and DT_ variants present for DT_PLTRELSZ");
        }},
        {"malformed dynamic relocation mismatched tag variants", [] {
            RejectDynamicRelocations(DynamicFixture({{Elfpatcher::DT_RELA, 0x1050}, {Elfpatcher::DT_OS_RELASZ, 24}}), "Mismatched DT_RELA and DT_RELASZ tag variants");
            RejectDynamicRelocations(DynamicFixture({{Elfpatcher::DT_OS_RELA, 0x1050}, {Elfpatcher::DT_RELASZ, 24}}), "Mismatched DT_RELA and DT_RELASZ tag variants");
            RejectDynamicRelocations(DynamicFixture({{Elfpatcher::DT_JMPREL, 0x1050}, {Elfpatcher::DT_OS_PLTRELSZ, 24}}), "Mismatched DT_JMPREL and DT_PLTRELSZ tag variants");
            RejectDynamicRelocations(DynamicFixture({{Elfpatcher::DT_OS_JMPREL, 0x1050}, {Elfpatcher::DT_PLTRELSZ, 24}}), "Mismatched DT_JMPREL and DT_PLTRELSZ tag variants");
        }},
        {"malformed dynamic relocation unaligned table sizes", [] {
            for (const std::uint64_t sz : {1ull, 23ull, 25ull, 47ull}) {
                RejectDynamicRelocations(DynamicFixture({{Elfpatcher::DT_RELA, 0x1050}, {Elfpatcher::DT_RELASZ, sz}}), "Invalid relocation table size");
            }
            for (const std::uint64_t sz : {1ull, 7ull, 9ull, 15ull}) {
                RejectDynamicRelocations(DynamicFixture({{Elfpatcher::DT_RELR, 0x1050}, {Elfpatcher::DT_RELRSZ, sz}, {Elfpatcher::DT_RELRENT, 8}}), "Invalid DT_RELRSZ: expected a multiple of 8 bytes");
            }
            for (const std::uint64_t sz : {1ull, 23ull, 25ull, 47ull}) {
                RejectDynamicRelocations(DynamicFixture({{Elfpatcher::DT_JMPREL, 0x1050}, {Elfpatcher::DT_PLTRELSZ, sz}}), "Invalid relocation table size");
            }
        }},
        {"malformed dynamic relocation invalid entry size", [] {
            for (const std::uint64_t ent : {4ull, 16ull, 24ull}) {
                RejectDynamicRelocations(DynamicFixture({{Elfpatcher::DT_RELR, 0x1050}, {Elfpatcher::DT_RELRSZ, 8}, {Elfpatcher::DT_RELRENT, ent}}), "Invalid DT_RELRENT: expected 8 bytes");
            }
        }},
        {"DT_STRTAB and DT_STRSZ bounds", [] {
            RejectDynamicTagPointer(DynamicFixture({{Elfpatcher::DT_STRTAB, 0x9000}}), Elfpatcher::DT_STRTAB);
            RejectDynamicTagSize(DynamicFixture({{Elfpatcher::DT_STRTAB, 0x1050}, {Elfpatcher::DT_STRSZ, 0x300}}), Elfpatcher::DT_STRTAB, Elfpatcher::DT_STRSZ);
        }},
        {"valid dynamic tags and table translations", [] {
            auto bytes = DynamicFixture({
                {Elfpatcher::DT_SYMTAB, 0x1050},
                {Elfpatcher::DT_HASH, 0x1070},
                {Elfpatcher::DT_JMPREL, 0x1090},
                {Elfpatcher::DT_PLTRELSZ, 48}
            });
            Relinker::ElfReader reader(std::move(bytes));
            const auto phs = reader.ReadProgramHeaders();
            Require(phs.size() == 2 && phs[1].Type == 2);
            const auto tags = reader.ReadDynamicTags(phs[1]);
            Require(tags.size() == 4);
            Require(tags[0].Tag == Elfpatcher::DT_SYMTAB && tags[0].Value == 0x1050);
            Require(tags[1].Tag == Elfpatcher::DT_HASH && tags[1].Value == 0x1070);
            Require(tags[2].Tag == Elfpatcher::DT_JMPREL && tags[2].Value == 0x1090);
            Require(tags[3].Tag == Elfpatcher::DT_PLTRELSZ && tags[3].Value == 48);

            const auto symtabOffset = reader.TranslateVirtualAddress(0x1050);
            Require(symtabOffset == 0x250);
            Relinker::ProgramHeader symHeader{};
            symHeader.Offset = symtabOffset;
            symHeader.FileSize = 24;
            const auto symData = reader.ReadSegment(symHeader);
            Require(symData.size() == 24);

            const auto hashOffset = reader.TranslateVirtualAddress(0x1070);
            Require(hashOffset == 0x270);
            Relinker::ProgramHeader hashHeader{};
            hashHeader.Offset = hashOffset;
            hashHeader.FileSize = 16;
            const auto hashData = reader.ReadSegment(hashHeader);
            Require(hashData.size() == 16);

            const auto jmprelOffset = reader.TranslateVirtualAddress(0x1090);
            Require(jmprelOffset == 0x290);
            Relinker::ProgramHeader jmprelHeader{};
            jmprelHeader.Offset = jmprelOffset;
            jmprelHeader.FileSize = 48;
            const auto jmprelData = reader.ReadSegment(jmprelHeader);
            Require(jmprelData.size() == 48);
        }},
        {"valid dynamic relocation tables and table translations", [] {
            auto bytes = DynamicFixture({
                {Elfpatcher::DT_RELA, 0x1050},
                {Elfpatcher::DT_RELASZ, 48},
                {Elfpatcher::DT_RELAENT, 24},
                {Elfpatcher::DT_JMPREL, 0x1080},
                {Elfpatcher::DT_PLTRELSZ, 24},
                {Elfpatcher::DT_PLTREL, 7},
                {Elfpatcher::DT_RELR, 0x1098},
                {Elfpatcher::DT_RELRSZ, 16},
                {Elfpatcher::DT_RELRENT, 8}
            });
            Relinker::ElfReader reader(std::move(bytes));
            const auto phs = reader.ReadProgramHeaders();
            Require(phs.size() == 2 && phs[1].Type == 2);
            const auto tags = reader.ReadDynamicTags(phs[1]);
            Require(tags.size() == 9);
            Require(tags[0].Tag == Elfpatcher::DT_RELA && tags[0].Value == 0x1050);
            Require(tags[1].Tag == Elfpatcher::DT_RELASZ && tags[1].Value == 48);
            Require(tags[2].Tag == Elfpatcher::DT_RELAENT && tags[2].Value == 24);
            Require(tags[3].Tag == Elfpatcher::DT_JMPREL && tags[3].Value == 0x1080);
            Require(tags[4].Tag == Elfpatcher::DT_PLTRELSZ && tags[4].Value == 24);
            Require(tags[5].Tag == Elfpatcher::DT_PLTREL && tags[5].Value == 7);
            Require(tags[6].Tag == Elfpatcher::DT_RELR && tags[6].Value == 0x1098);
            Require(tags[7].Tag == Elfpatcher::DT_RELRSZ && tags[7].Value == 16);
            Require(tags[8].Tag == Elfpatcher::DT_RELRENT && tags[8].Value == 8);

            const auto relaOffset = reader.TranslateVirtualAddress(0x1050);
            Require(relaOffset == 0x250);
            Relinker::ProgramHeader relaHeader{};
            relaHeader.Offset = relaOffset;
            relaHeader.FileSize = 48;
            const auto relaData = reader.ReadSegment(relaHeader);
            Require(relaData.size() == 48);

            const auto jmprelOffset = reader.TranslateVirtualAddress(0x1080);
            Require(jmprelOffset == 0x280);
            Relinker::ProgramHeader jmprelHeader{};
            jmprelHeader.Offset = jmprelOffset;
            jmprelHeader.FileSize = 24;
            const auto jmprelData = reader.ReadSegment(jmprelHeader);
            Require(jmprelData.size() == 24);

            const auto relrOffset = reader.TranslateVirtualAddress(0x1098);
            Require(relrOffset == 0x298);
            Relinker::ProgramHeader relrHeader{};
            relrHeader.Offset = relrOffset;
            relrHeader.FileSize = 16;
            const auto relrData = reader.ReadSegment(relrHeader);
            Require(relrData.size() == 16);
        }},
        {"valid OS dynamic relocation tables and table translations", [] {
            auto bytes = DynamicFixture({
                {Elfpatcher::DT_OS_RELA, 0x1050},
                {Elfpatcher::DT_OS_RELASZ, 24},
                {Elfpatcher::DT_OS_RELAENT, 24},
                {Elfpatcher::DT_OS_JMPREL, 0x1068},
                {Elfpatcher::DT_OS_PLTRELSZ, 24},
                {Elfpatcher::DT_OS_PLTREL, 7}
            });
            Relinker::ElfReader reader(std::move(bytes));
            const auto phs = reader.ReadProgramHeaders();
            Require(phs.size() == 2 && phs[1].Type == 2);
            const auto tags = reader.ReadDynamicTags(phs[1]);
            Require(tags.size() == 6);
            Require(tags[0].Tag == Elfpatcher::DT_OS_RELA && tags[0].Value == 0x1050);
            Require(tags[1].Tag == Elfpatcher::DT_OS_RELASZ && tags[1].Value == 24);
            Require(tags[2].Tag == Elfpatcher::DT_OS_RELAENT && tags[2].Value == 24);
            Require(tags[3].Tag == Elfpatcher::DT_OS_JMPREL && tags[3].Value == 0x1068);
            Require(tags[4].Tag == Elfpatcher::DT_OS_PLTRELSZ && tags[4].Value == 24);
            Require(tags[5].Tag == Elfpatcher::DT_OS_PLTREL && tags[5].Value == 7);

            const auto relaOffset = reader.TranslateVirtualAddress(0x1050);
            Require(relaOffset == 0x250);
            Relinker::ProgramHeader relaHeader{};
            relaHeader.Offset = relaOffset;
            relaHeader.FileSize = 24;
            const auto relaData = reader.ReadSegment(relaHeader);
            Require(relaData.size() == 24);
        }},
        {"valid DT_REL dynamic relocation tables and table translations", [] {
            auto bytes = DynamicFixture({
                {Elfpatcher::DT_REL, 0x1050},
                {Elfpatcher::DT_RELSZ, 32},
                {Elfpatcher::DT_RELENT, 16}
            });
            Relinker::ElfReader reader(std::move(bytes));
            const auto phs = reader.ReadProgramHeaders();
            Require(phs.size() == 2 && phs[1].Type == 2);
            const auto tags = reader.ReadDynamicTags(phs[1]);
            Require(tags.size() == 3);
            Require(tags[0].Tag == Elfpatcher::DT_REL && tags[0].Value == 0x1050);
            Require(tags[1].Tag == Elfpatcher::DT_RELSZ && tags[1].Value == 32);
            Require(tags[2].Tag == Elfpatcher::DT_RELENT && tags[2].Value == 16);

            const auto relOffset = reader.TranslateVirtualAddress(0x1050);
            Require(relOffset == 0x250);
            Relinker::ProgramHeader relHeader{};
            relHeader.Offset = relOffset;
            relHeader.FileSize = 32;
            const auto relData = reader.ReadSegment(relHeader);
            Require(relData.size() == 32);
        }},
        {"sh_link section header index bounds", [] {
            for (const std::uint32_t type : {2u, 11u, 4u, 9u, 6u}) {
                auto bytes = Fixture();
                Write<std::uint32_t>(bytes, 196, type);
                Write<std::uint32_t>(bytes, 232, 3);
                RejectSections(std::move(bytes), "Section link index out of bounds", 232);

                auto valid = Fixture();
                Write<std::uint32_t>(valid, 196, type);
                Write<std::uint32_t>(valid, 232, 2);
                if (type == 4) Write<std::uint64_t>(valid, 248, 24);
                if (type == 9 || type == 6) Write<std::uint64_t>(valid, 248, 16);
                const auto sections = Relinker::ElfReader(std::move(valid)).ReadSectionHeaders();
                Require(sections.size() == 3 && sections[1].Link == 2);
            }
        }},
        {"unused section link fields are preserved", [] {
            for (const std::uint32_t type : {0u, 1u, 3u, 8u, 14u, 15u}) {
                auto bytes = Fixture();
                Write<std::uint32_t>(bytes, 196, type);
                Write<std::uint32_t>(bytes, 232, 99);
                const auto sections = Relinker::ElfReader(std::move(bytes)).ReadSectionHeaders();
                Require(sections.size() == 3 && sections[1].Link == 99);
            }
        }},
        {"SHT_DYNSYM section entry size mismatch", [] {
            for (const std::uint64_t entrySize : {0ULL, 1ULL, 16ULL, 20ULL, 23ULL, 25ULL, 32ULL, 64ULL}) {
                auto bytes = Fixture();
                Write<std::uint32_t>(bytes, 196, 11);
                Write<std::uint64_t>(bytes, 248, entrySize);
                RejectSections(std::move(bytes));
            }
        }},
        {"SHT_RELA section entry size mismatch", [] {
            for (const std::uint64_t entrySize : {0ULL, 1ULL, 16ULL, 20ULL, 23ULL, 25ULL, 32ULL, 64ULL}) {
                auto bytes = Fixture();
                Write<std::uint32_t>(bytes, 196, 4);
                Write<std::uint64_t>(bytes, 248, entrySize);
                RejectSections(std::move(bytes));
            }
        }},
        {"SHT_DYNAMIC section entry size mismatch", [] {
            for (const std::uint64_t entrySize : std::initializer_list<std::uint64_t>{0ULL, 1ULL, 8ULL, 15ULL, 17ULL, 24ULL, 32ULL, 64ULL, std::numeric_limits<std::uint64_t>::max()}) {
                auto bytes = Fixture();
                Write<std::uint32_t>(bytes, 196, 6);
                Write<std::uint64_t>(bytes, 248, entrySize);
                RejectSections(std::move(bytes), "Invalid dynamic section entry size", 248);
            }
        }},
        {"SHT_REL section entry size mismatch", [] {
            for (const std::uint64_t entrySize : {0ULL, 1ULL, 8ULL, 12ULL, 15ULL, 17ULL, 24ULL, 32ULL}) {
                auto bytes = Fixture();
                Write<std::uint32_t>(bytes, 196, 9);
                Write<std::uint64_t>(bytes, 248, entrySize);
                RejectSections(std::move(bytes));
            }
        }},
        {"file smaller than ELF header size", [] {
            for (const std::size_t size : {0ULL, 1ULL, 16ULL, 32ULL, 63ULL}) {
                Bytes bytes(size);
                RejectHeader(bytes, "File too small for ELF header");
                RejectMagic(std::move(bytes), "File too small for ELF header");
            }
        }},
        {"SELF container magic rejection", [] {
            for (const std::uint32_t magic : {0x1d3d154fu, 0xeef51454u}) {
                auto bytes = Fixture();
                Write<std::uint32_t>(bytes, 0, magic);
                RejectHeader(bytes, "The input is a SELF container, not an ELF");
                RejectMagic(std::move(bytes), "The input is a SELF container, not an ELF");
            }
        }},
        {"invalid ELF magic number", [] {
            for (const auto& magic : {
                std::vector<std::uint8_t>{0x00, 'E', 'L', 'F'},
                std::vector<std::uint8_t>{0x7f, 'e', 'l', 'f'},
                std::vector<std::uint8_t>{0x7f, 'A', 'B', 'C'},
                std::vector<std::uint8_t>{'B', 'O', 'Y', 'K'}
            }) {
                auto bytes = Fixture();
                std::memcpy(bytes.data(), magic.data(), 4);
                RejectHeader(bytes, "Invalid ELF magic number");
                RejectMagic(std::move(bytes), "Invalid ELF magic number");
            }
        }},
        {"invalid ELF class", [] {
            for (const std::uint8_t cls : {0u, 1u, 3u, 255u}) {
                auto bytes = Fixture();
                bytes[4] = cls;
                RejectHeader(std::move(bytes), "Expected little-endian ELF64 version 1");
            }
        }},
        {"invalid ELF data encoding", [] {
            for (const std::uint8_t encoding : {0u, 2u, 3u, 255u}) {
                auto bytes = Fixture();
                bytes[5] = encoding;
                RejectHeader(std::move(bytes), "Expected little-endian ELF64 version 1");
            }
        }},
        {"invalid ELF version in ident", [] {
            for (const std::uint8_t version : {0u, 2u, 3u, 255u}) {
                auto bytes = Fixture();
                bytes[6] = version;
                RejectHeader(std::move(bytes), "Expected little-endian ELF64 version 1");
            }
        }},
        {"invalid ELF machine", [] {
            for (const std::uint16_t machine : {0u, 3u, 40u, 61u, 63u, 183u, 0xffffu}) {
                auto bytes = Fixture();
                Write<std::uint16_t>(bytes, 0x12, machine);
                RejectHeader(std::move(bytes), "Expected an x86-64 ELF");
            }
        }},
        {"unsupported ELF object version", [] {
            for (const std::uint32_t version : {0u, 2u, 3u, 0xffffffffu}) {
                auto bytes = Fixture();
                Write<std::uint32_t>(bytes, 0x14, version);
                RejectHeader(std::move(bytes), "Unsupported ELF object version: expected 1", 0x14);
            }
        }},
        {"invalid ELF header size", [] {
            for (const std::uint16_t size : {0u, 52u, 60u, 63u, 65u, 128u, 0xffffu}) {
                auto bytes = Fixture();
                Write<std::uint16_t>(bytes, 0x34, size);
                RejectHeader(std::move(bytes), "Invalid ELF header size: expected 64 bytes", 0x34);
            }
        }},
        {"ELF program header entry size mismatch", [] {
            for (const std::uint16_t entrySize : {0u, 48u, 55u, 57u, 64u, 0xffffu}) {
                auto bytes = Fixture();
                Write<std::uint16_t>(bytes, 0x36, entrySize);
                RejectProgramHeaders(std::move(bytes), "Invalid ELF program header entry size: expected 56 bytes", 0x36);
            }
        }},
        {"valid ELF header fields", [] {
            const auto header = Relinker::ElfReader(Fixture()).ReadHeader();
            Require(header.Machine == 62);
            Require(header.Type == 3);
            Require(header.ProgramHeaderEntrySize == 56);
            Require(header.ProgramHeaderCount == 1);
            Require(header.SectionHeaderEntrySize == 64);
            Require(header.SectionHeaderCount == 3);
            Require(header.SectionHeaderStringIndex == 2);
        }},
        {"PT_NULL ignores unused program header fields", [] {
            auto bytes = Fixture();
            Write<std::uint32_t>(bytes, 64, 0);
            Write<std::uint32_t>(bytes, 68, 0xffffffffu);
            for (const std::size_t offset : {72u, 80u, 88u, 96u, 104u, 112u}) {
                Write<std::uint64_t>(bytes, offset, std::numeric_limits<std::uint64_t>::max());
            }
            const auto headers = Relinker::ElfReader(std::move(bytes)).ReadProgramHeaders();
            Require(headers.size() == 1 && headers[0].Type == 0);
            Require(headers[0].Alignment == std::numeric_limits<std::uint64_t>::max());
        }},
        {"valid program header alignment powers of two", [] {
            for (const std::uint64_t align : {0ULL, 1ULL, 2ULL, 4ULL, 8ULL, 16ULL, 0x1000ULL, 0x4000ULL, 0x10000ULL}) {
                auto bytes = Fixture();
                Write<std::uint64_t>(bytes, 64 + 48, align);
                const auto headers = Relinker::ElfReader(std::move(bytes)).ReadProgramHeaders();
                Require(headers.size() == 1 && headers[0].Alignment == align);
            }
        }},
        {"Sony segment headers parsed and read", [] {
            for (const std::uint32_t type : {PT_SCE_DYNLIBDATA, PT_SCE_RELA, PT_SCE_LIBVERSION}) {
                auto bytes = SonySegmentFixture(type, 0x240, 0x2000, 16, 16);
                Relinker::ElfReader reader(std::move(bytes));
                const auto headers = reader.ReadProgramHeaders();
                Require(headers.size() == 2 && headers[1].Type == type && headers[1].MappedAddress == 0x2000);
                const auto segmentBytes = reader.ReadSegment(headers[1]);
                Require(segmentBytes.size() == 16);
            }
        }},
        {"Sony segment invalid virtual addresses", [] {
            for (const std::uint32_t type : {PT_SCE_DYNLIBDATA, PT_SCE_RELA, PT_SCE_LIBVERSION}) {
                constexpr std::uint64_t addresses[] = {0, 0x0fff, 0x1020, 0x2000, 0x2008, std::numeric_limits<std::uint64_t>::max() - 15, std::numeric_limits<std::uint64_t>::max()};
                for (const std::uint64_t address : addresses) {
                    RejectAddress(SonySegmentFixture(type, 0x240, address, 16, 16), address);
                }
                const Relinker::ElfReader reader(SonySegmentFixture(type, 0x240, 0x2000, 16, 16));
                Require(reader.TranslateVirtualAddress(0x1008) == 0x248);
            }
        }},
        {"Sony segment unaligned file offsets", [] {
            for (const std::uint32_t type : {PT_SCE_DYNLIBDATA, PT_SCE_RELA, PT_SCE_LIBVERSION}) {
                auto bytes = SonySegmentFixture(type, 0x241, 0x2000, 16, 16, 8);
                Relinker::ElfReader reader(std::move(bytes));
                const auto headers = reader.ReadProgramHeaders();
                Require(headers.size() == 2 && headers[1].Offset == 0x241);
                const auto segmentBytes = reader.ReadSegment(headers[1]);
                Require(segmentBytes.size() == 16);
                auto endBytes = SonySegmentFixture(type, 0x2ef, 0x2000, 17, 17, 1);
                Relinker::ElfReader endReader(std::move(endBytes));
                const auto endHeaders = endReader.ReadProgramHeaders();
                Require(endHeaders.size() == 2 && endHeaders[1].Offset == 0x2ef);
                Require(endReader.ReadSegment(endHeaders[1]).size() == 17);
            }
        }},
        {"Sony segment unaligned offset overflow", [] {
            for (const std::uint32_t type : {PT_SCE_DYNLIBDATA, PT_SCE_RELA, PT_SCE_LIBVERSION}) {
                constexpr std::uint64_t offsets[] = {0x2f1, 0x300, 0x301, std::numeric_limits<std::uint64_t>::max() - 7, std::numeric_limits<std::uint64_t>::max()};
                for (const std::uint64_t offset : offsets) {
                    auto bytes = SonySegmentFixture(type, offset, 0x2000, 16, 16);
                    Relinker::ElfReader reader(std::move(bytes));
                    const auto headers = reader.ReadProgramHeaders();
                    Require(headers.size() == 2 && headers[1].Offset == offset);
                    RejectSegment(reader, headers[1]);
                }
            }
        }},
        {"Sony segment table bounds overflow", [] {
            for (const std::uint32_t type : {PT_SCE_DYNLIBDATA, PT_SCE_RELA, PT_SCE_LIBVERSION}) {
                for (const std::size_t size : {0x298 + 1, 0x298 + 20, 0x298 + 55}) {
                    auto bytes = SonySegmentFixture(type, 0x240, 0x2000, 16, 16);
                    bytes.resize(size);
                    RejectProgramHeaders(bytes);
                    RejectAddress(std::move(bytes), 0x1008);
                }
                for (const std::uint64_t offset : {std::uint64_t{0x300}, std::uint64_t{0x301}, std::numeric_limits<std::uint64_t>::max() - 55, std::numeric_limits<std::uint64_t>::max() - 31, std::numeric_limits<std::uint64_t>::max()}) {
                    auto bytes = SonySegmentFixture(type, 0x240, 0x2000, 16, 16);
                    Write(bytes, 32, offset);
                    RejectProgramHeaders(bytes);
                    RejectAddress(std::move(bytes), 0x1008);
                }
                auto overflowCount = SonySegmentFixture(type, 0x240, 0x2000, 16, 16);
                Write<std::uint16_t>(overflowCount, 56, 0xffff);
                RejectProgramHeaders(overflowCount);
                RejectAddress(std::move(overflowCount), 0x1008);
            }
        }},
        {"Sony segment unaligned table offset", [] {
            for (const std::uint32_t type : {PT_SCE_DYNLIBDATA, PT_SCE_RELA, PT_SCE_LIBVERSION}) {
                auto bytes = Fixture();
                std::memmove(bytes.data() + 65, bytes.data() + 64, 56);
                Write<std::uint32_t>(bytes, 65 + 56, type);
                Write<std::uint32_t>(bytes, 65 + 60, 4);
                Write<std::uint64_t>(bytes, 65 + 64, 0x241);
                Write<std::uint64_t>(bytes, 65 + 72, 0x2000);
                Write<std::uint64_t>(bytes, 65 + 80, 0x2000);
                Write<std::uint64_t>(bytes, 65 + 88, 16);
                Write<std::uint64_t>(bytes, 65 + 96, 16);
                Write<std::uint64_t>(bytes, 65 + 104, 1);
                Write<std::uint64_t>(bytes, 32, 65);
                Write<std::uint16_t>(bytes, 56, 2);
                Relinker::ElfReader reader(bytes);
                const auto headers = reader.ReadProgramHeaders();
                Require(headers.size() == 2 && headers[1].Type == type && headers[1].Offset == 0x241);
                const auto segmentBytes = reader.ReadSegment(headers[1]);
                Require(segmentBytes.size() == 16);
                auto truncated = bytes;
                truncated.resize(65 + 2 * 56 - 1);
                RejectProgramHeaders(truncated);
                RejectAddress(std::move(truncated), 0x1008);
            }
        }},
        {"Sony segment empty segment bounds", [] {
            for (const std::uint32_t type : {PT_SCE_DYNLIBDATA, PT_SCE_RELA, PT_SCE_LIBVERSION}) {
                auto atEof = SonySegmentFixture(type, 0x300, 0x2000, 0, 0);
                Relinker::ElfReader atEofReader(std::move(atEof));
                const auto atEofHeaders = atEofReader.ReadProgramHeaders();
                Require(atEofHeaders.size() == 2 && atEofHeaders[1].Offset == 0x300);
                Require(atEofReader.ReadSegment(atEofHeaders[1]).empty());
                constexpr std::uint64_t offsets[] = {0x301, std::numeric_limits<std::uint64_t>::max()};
                for (const std::uint64_t offset : offsets) {
                    auto beyond = SonySegmentFixture(type, offset, 0x2000, 0, 0);
                    Relinker::ElfReader beyondReader(std::move(beyond));
                    const auto beyondHeaders = beyondReader.ReadProgramHeaders();
                    Require(beyondHeaders.size() == 2 && beyondHeaders[1].Offset == offset);
                    RejectSegment(beyondReader, beyondHeaders[1]);
                }
            }
        }},
    };
    std::size_t failures = 0;
    for (const auto& [name, test] : cases) {
        try {
            test();
            std::cout << "PASS: " << name << '\n';
        } catch (const std::exception& error) {
            ++failures;
            std::cerr << "FAIL: " << name << ": " << error.what() << '\n';
        }
    }
    return failures == 0 ? 0 : 1;
}
