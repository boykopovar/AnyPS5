#include <relinker/parsing/Self/SelfReader.hpp>
#include <domain/Types.hpp>
#include <fstream>
#include <iostream>
#include <iterator>

namespace {

std::vector<std::uint8_t> Read(const char* path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) throw std::runtime_error("Cannot open fixture");
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

}

int main(int argc, char** argv) {
    if (argc != 2 && argc != 3) return 1;
    const auto input = Read(argv[1]);
    try {
        const auto elf = Relinker::SelfReader::Unwrap(input);
        if (argc == 3 && Relinker::SelfReader::Measure(input) == elf.size() && elf == Read(argv[2])) return 0;
        std::cerr << "Unexpected ELF output of " << elf.size() << " bytes\n";
    } catch (const Domain::RelinkerException& error) {
        if (argc == 2) return 0;
        std::cerr << error.what() << '\n';
    }
    return 1;
}
