#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Resources.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <iostream>
#include <mutex>
#include <string>
#include <utility>

namespace AgcDriver {

struct VulkanDeviceTestAccess {
    static Graphics::Context ContextOf(const VulkanDevice& device) { return device.graphicsContext(); }
};

}

namespace {

namespace Graphics = AgcDriver::Graphics;
using Graphics::Require;

constexpr std::size_t Page = 0x4000;
constexpr std::size_t HostPage = 0x1000;
constexpr std::size_t ImportedBytes = 16 * Page;
constexpr std::size_t ProbedBytes = 4 * Page;
constexpr int CpuGpuReadWrite = 0x33;
constexpr int CpuReadWrite = 0x3;

class DirectBlock {
public:
    explicit DirectBlock(std::size_t size) : bytes(size) {
        Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, bytes, 0x10000, 0, &phys) == 0, "import use: cannot allocate direct memory");
        Require(sceKernelMapDirectMemory(&address, bytes, CpuGpuReadWrite, 0, phys, 0x10000) == 0, "import use: cannot map direct memory");
    }

    ~DirectBlock() {
        sceKernelMunmap(Address(), bytes);
        sceKernelReleaseDirectMemory(phys, bytes);
    }

    DirectBlock(const DirectBlock&) = delete;
    DirectBlock& operator=(const DirectBlock&) = delete;

    std::uint64_t Address() const { return reinterpret_cast<std::uint64_t>(address); }
    unsigned char* Data() const { return static_cast<unsigned char*>(address); }

private:
    std::size_t bytes;
    std::int64_t phys = 0;
    void* address = nullptr;
};

void ClassifiesDirectAndMappedBytes() {
    DirectBlock direct(ProbedBytes);
    Require(sceKernelMprotect(direct.Data() + Page, Page, 0) == 0, "import use: cannot take the access away from one direct page");
    void* flexible = nullptr;
    Require(sceKernelMapFlexibleMemory(&flexible, ProbedBytes, CpuReadWrite, 0) == 0, "import use: cannot map flexible memory");
    std::array<std::pair<std::uintptr_t, std::uintptr_t>, 2> spans{{{direct.Address(), direct.Address() + ProbedBytes}, {reinterpret_cast<std::uintptr_t>(flexible), reinterpret_cast<std::uintptr_t>(flexible) + ProbedBytes}}};
    std::sort(spans.begin(), spans.end());
    const std::array<std::uintptr_t, 4> bounds{spans[0].first, spans[0].second, spans[1].first, spans[1].second};
    std::uint64_t inDirect = 0;
    std::uint64_t mapped = 0;
    Require(DirectMemoryUse_nid_no_patch(bounds.data(), 2, &inDirect, &mapped), "import use: the direct memory walk found a lock busy in a quiet process");
    Require(inDirect == ProbedBytes, "import use: the direct part is " + std::to_string(inDirect) + " bytes, not " + std::to_string(ProbedBytes));
    Require(mapped == ProbedBytes - Page, "import use: the mapped direct part is " + std::to_string(mapped) + " bytes, not " + std::to_string(ProbedBytes - Page));
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(flexible), ProbedBytes) == 0, "import use: cannot unmap flexible memory");
}

void FormatsEveryCount() {
    Graphics::HostImportUse use;
    use.measured = true;
    use.imports = 3;
    use.bytes = 10u << 20u;
    use.retiredPinned = 1u << 20u;
    use.direct = 8u << 20u;
    use.mapped = 6u << 20u;
    use.knownZero = 2u << 20u;
    use.walkMs = 0.25;
    const std::string expected = "[import-use] 3 live imports over 10.0 MiB/2560 pages, retired and still pinned 1.0 MiB; in direct memory 8.0/2048 (mapped by the title 6.0/1536, allocated but not mapped 2.0/512), outside direct memory 2.0/512; known-zero when imported 2.0/512; walk 0.25 ms";
    const auto text = Graphics::FormatHostImportUse(use);
    Require(text == expected, "import use: formatted as\n" + text + "\ninstead of\n" + expected);
}

bool Fill(AgcDriver::VulkanDevice& device, std::uint64_t address) {
    const std::array<std::uint32_t, 4> pattern{0x11111111u, 0x22222222u, 0x33333333u, 0x44444444u};
    std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
    const bool filled = device.FillBuffer(address, HostPage, pattern);
    device.WaitIdle();
    return filled;
}

int CountsAnImport() {
    auto device = OpenVulkanTestDevice();
    if (!device) return VulkanTestSkipped;
    if (AgcDriver::VulkanDeviceTestAccess::ContextOf(*device).hostImportAlignment == 0) {
        std::puts("skipped, the device does not import guest memory");
        return VulkanTestSkipped;
    }
    const auto before = Graphics::MeasureHostImportUse();
    Require(before.measured, "import use: the walk on a fresh device found a lock busy in a quiet process");
    DirectBlock direct(ImportedBytes);
    direct.Data()[0] = 1;
    if (!Fill(*device, direct.Address())) {
        std::puts("skipped, the device did not import the direct memory");
        return VulkanTestSkipped;
    }
    const auto use = Graphics::MeasureHostImportUse();
    Graphics::ClearHostImports(device->Device());
    Require(use.measured, "import use: the walk found a lock busy in a quiet process");
    Require(use.imports == before.imports + 1 && use.bytes == before.bytes + ImportedBytes, "import use: " + std::to_string(use.imports - before.imports) + " imports over " + std::to_string(use.bytes - before.bytes) + " bytes, not one over " + std::to_string(ImportedBytes));
    Require(use.retiredPinned == before.retiredPinned, "import use: " + std::to_string(use.retiredPinned - before.retiredPinned) + " retired bytes still pinned");
    Require(use.direct == before.direct + ImportedBytes && use.mapped == before.mapped + ImportedBytes, "import use: " + std::to_string(use.direct - before.direct) + " bytes in direct memory and " + std::to_string(use.mapped - before.mapped) + " mapped, not " + std::to_string(ImportedBytes) + " of each");
#ifdef _WIN32
    const std::uint64_t zero = ImportedBytes - HostPage;
#else
    const std::uint64_t zero = 0;
#endif
    Require(use.knownZero == before.knownZero + zero, "import use: " + std::to_string(use.knownZero - before.knownZero) + " bytes known to be zero when imported, not " + std::to_string(zero));
    return 0;
}

}

int main() {
    try {
        FormatsEveryCount();
        ClassifiesDirectAndMappedBytes();
        if (const int result = CountsAnImport(); result != 0) return result;
        std::puts("host import use tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
