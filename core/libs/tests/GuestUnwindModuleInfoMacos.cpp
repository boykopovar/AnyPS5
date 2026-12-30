#include "prx/libkernel/include/Api.hpp"
#include "SceTypes.hpp"
#include "prx/libc/include/specifics/linux/ElfTypes.hpp"
#include "tests/GuestUnwindModuleInfoFixture.hpp"
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <stdexcept>

struct GuestImageMeta {
    std::uint64_t version = 2;
    std::uint64_t loadBias = 0;
    std::uint8_t unused[0x48] = {};
    std::uint64_t count = 0;
    Elf64_Phdr headers[3] = {};
};
static_assert(offsetof(GuestImageMeta, count) == 0x58 && offsetof(GuestImageMeta, headers) == 0x60);

[[gnu::section("__APS5DATA,__meta"), gnu::used]] static GuestImageMeta meta;
static UnwindFixture fixture;
static std::uint64_t moduleData = 1;

static void Require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

static std::uint64_t Address(const void* pointer) {
    return reinterpret_cast<std::uint64_t>(pointer);
}

static void Describe(bool withHeader, std::uint64_t loadSize) {
    meta.count = withHeader ? 3 : 2;
    meta.headers[0] = {};
    meta.headers[0].p_type = PT_LOAD;
    meta.headers[0].p_vaddr = Address(&fixture);
    meta.headers[0].p_flags = PF_R | PF_X;
    meta.headers[0].p_memsz = loadSize;
    meta.headers[1] = {};
    meta.headers[1].p_type = PT_LOAD;
    meta.headers[1].p_flags = PF_R | PF_W;
    meta.headers[1].p_offset = 0x4000;
    meta.headers[1].p_vaddr = Address(&moduleData);
    meta.headers[1].p_memsz = sizeof(moduleData);
    meta.headers[2] = {};
    meta.headers[2].p_type = PT_GNU_EH_FRAME;
    meta.headers[2].p_vaddr = Address(&fixture.header);
    meta.headers[2].p_memsz = sizeof(fixture.header);
}

static ModuleInfoForUnwind Query() {
    ModuleInfoForUnwind info{};
    info.st_size = sizeof(ModuleInfoForUnwind);
    Require(sceKernelGetModuleInfoForUnwind(Address(&fixture.frames), 1, &info) == 0, "unwind query failed");
    Require(info.st_size == sizeof(ModuleInfoForUnwind), "unwind info has the wrong size");
    Require(info.seg0_addr == Address(&fixture) && info.seg0_size == sizeof(fixture), "unwind segment is not the fixture's load segment");
    return info;
}

static void RequireTables(std::uint64_t size) {
    const auto info = Query();
    Require(info.eh_frame_hdr_addr == Address(&fixture.header), "wrong EH header address");
    Require(info.eh_frame_addr == Address(&fixture.frames), "wrong EH frame address");
    Require(info.eh_frame_size == size, "EH frame size must include the four-byte terminator");
}

static void RequireDataSegment() {
    const auto expected = Query();
    ModuleInfoForUnwind info{};
    info.st_size = sizeof(info);
    Require(sceKernelGetModuleInfoForUnwind(Address(&moduleData), 2, &info) == 0, "flags 2 must accept an address in the data segment");
    Require(std::memcmp(&info, &expected, sizeof(info)) == 0, "flags 2 must report the module's first segment and tables");
    for (const auto address : {Address(&fixture), std::uint64_t{0x10}}) {
        info.st_size = sizeof(info);
        Require(sceKernelGetModuleInfoForUnwind(address, 2, &info) == static_cast<int>(0x80020003), "flags 2 must reject an address outside the data segment");
        const ModuleInfoForUnwind empty{};
        Require(std::memcmp(&info, &empty, sizeof(info)) == 0, "ESRCH with flags 2 must clear the structure");
    }
}

static bool QueryThrows() {
    ModuleInfoForUnwind info{};
    info.st_size = sizeof(ModuleInfoForUnwind);
    try {
        sceKernelGetModuleInfoForUnwind(Address(&fixture.frames), 1, &info);
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

int main() {
    try {
        fixture.header.frames = static_cast<std::int32_t>(Address(&fixture.frames) - (Address(&fixture.header) + 4));
        Describe(true, sizeof(fixture));
        RequireTables(4 + 12 + 4);
        RequireDataSegment();
        fixture.frames.terminator = 12;
        fixture.frames.spare[0] = 1;
        RequireTables(4 + 12 + 4 + 12 + 4);
        fixture.frames.terminator = 0;
        Describe(false, sizeof(fixture));
        const auto bare = Query();
        Require(bare.eh_frame_hdr_addr == 0 && bare.eh_frame_addr == 0 && bare.eh_frame_size == 0, "an image without PT_GNU_EH_FRAME reported tables");
        fixture.frames.terminator = 12;
        Describe(true, offsetof(UnwindFixture, frames) + offsetof(UnwindFixtureFrames, spareTerminator));
        Require(QueryThrows(), "a table whose terminator lies outside the image was accepted");
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
