#include <elfpatcher/windows/WindowsLoadImage.hpp>
#include <domain/Types.hpp>
#include <io/BufferUtils.hpp>
#include <cstdint>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

using namespace Elfpatcher::Windows;

namespace {

void RequireThrows(const std::function<void()>& operation, const std::string& message) {
    try {
        operation();
    } catch (const Domain::RelinkerException&) {
        return;
    }
    throw std::runtime_error(message);
}

void CheckSectionMerges() {
    std::vector<PeSection> sections;
    for (std::uint32_t index = 0; index < 97; ++index) {
        const auto flags = SectionRead | (index % 2 == 0 ? SectionWrite : SectionExecute);
        sections.push_back({".elf" + std::to_string(index), LoadRva + index * SectionAlignment, flags, {1}, SectionAlignment});
    }
    FitPeSectionLimit(sections);
    if (sections.size() != 97)
        throw std::runtime_error("Merged sections across a permission boundary");
    sections[0].Characteristics = sections[1].Characteristics;
    FitPeSectionLimit(sections);
    if (sections.size() != 97)
        throw std::runtime_error("Expanded a sparse gap larger than all backed data");
    sections[0].Data.resize(SectionAlignment - 1, 2);
    FitPeSectionLimit(sections);
    if (sections.size() != 96 || sections[0].VirtualSize != 2 * SectionAlignment ||
        sections[0].Data.size() != SectionAlignment + 1 || sections[0].Data[SectionAlignment - 1] != 0 ||
        sections[0].Data.back() != 1 || sections[1].Rva != LoadRva + 2 * SectionAlignment)
        throw std::runtime_error("Merging changed the mapped bytes or the virtual tail");
}

std::vector<std::uint8_t> ElfFixture() {
    std::vector<std::uint8_t> bytes(64, 0);
    bytes[0] = 0x7F;
    bytes[1] = 'E';
    bytes[2] = 'L';
    bytes[3] = 'F';
    bytes[4] = 2;
    bytes[5] = 1;
    bytes[6] = 1;
    Io::WriteU16(bytes, 16, 3);
    Io::WriteU16(bytes, 18, 62);
    return bytes;
}

}

int main() {
    try {
        CheckSectionMerges();
        const auto source = ElfFixture();
        const std::vector<Domain::ProgramHeader> headers = {{1, 5, 0, 0x1000, 0, 0, 0x1000, 0x1000}};
        const WindowsLoadImage image(source, headers, false);

        image.GetRelocatedAddress(0x1000);
        image.GetRelocatedAddress(0x1fff);
        image.GetRelocatedAddress(0x2000);

        RequireThrows([&] { image.GetRelocatedAddress(0x2001); },
            "GetRelocatedAddress accepted an address beyond the mapped image");
        RequireThrows([&] { image.GetRelocatedAddress(0xfff); },
            "GetRelocatedAddress accepted an address before the mapped image");

        std::cout << "Windows load image relocation bounds passed\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
