#ifdef __linux__
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include <array>
#include <cstdint>
#include <limits>
#include <stdexcept>

namespace {
void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

struct Extent {
    std::uintptr_t first;
    std::uintptr_t last;
};

Extent Merge(const ElfW(Phdr)* phdrs, int count) {
    dl_phdr_info image{};
    image.dlpi_addr = 0;
    image.dlpi_name = "";
    image.dlpi_phdr = phdrs;
    image.dlpi_phnum = static_cast<std::uint16_t>(count);
    Extent extent {std::numeric_limits<std::uintptr_t>::max(), 0};
    AgcDriver::GuestMemory::MergeGuestImageExtent(image, extent.first, extent.last);
    return extent;
}
}

int main() {
    std::array<ElfW(Phdr), 3> aliased {};
    aliased[0].p_type = PT_LOAD;
    aliased[0].p_offset = 0x1000;
    aliased[0].p_vaddr = 0;
    aliased[0].p_memsz = 0x1000;
    aliased[1].p_type = PT_LOAD;
    aliased[1].p_offset = 0x1000;
    aliased[1].p_vaddr = 0x401000;
    aliased[1].p_memsz = 0x2000;
    aliased[2].p_type = PT_LOAD;
    aliased[2].p_offset = 0x3000;
    aliased[2].p_vaddr = 0x500000;
    aliased[2].p_memsz = 0x100;
    {
        const auto extent = Merge(aliased.data(), static_cast<int>(aliased.size()));
        Require(extent.first == 0x401000, "the page-zero alias pulled the image base below its lowest real load");
        Require(extent.last == 0x501000, "the aliased image extent does not end at the highest real load");
    }
    {
        const auto extent = Merge(aliased.data() + 1, 2);
        Require(extent.first == 0x401000 && extent.last == 0x501000, "the same image without the page-zero alias changed its extent");
    }
    {
        std::array<ElfW(Phdr), 2> plain {};
        plain[0].p_type = PT_LOAD;
        plain[0].p_offset = 0;
        plain[0].p_vaddr = 0;
        plain[0].p_memsz = 0x1000;
        plain[1].p_type = PT_LOAD;
        plain[1].p_offset = 0x2000;
        plain[1].p_vaddr = 0x2000;
        plain[1].p_memsz = 0x1000;
        const auto extent = Merge(plain.data(), static_cast<int>(plain.size()));
        Require(extent.first == 0, "a real load at address zero was hidden");
    }
    return 0;
}
#else
int main() {
    return 0;
}
#endif
