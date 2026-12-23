#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "VulkanTestDevice.hpp"
#include <array>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

alignas(256) constexpr std::array<std::uint32_t, 8> UnsupportedVop1{0x7e00ff00u, 0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 8> UnsupportedSop1{0xbe807e80u, 0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 8> UnsupportedDs{0xdb000000u, 0x00000000u, 0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u};

struct Header {
    Shader shader{};
    ShaderUserData userData{};
    std::array<ShaderRegister, 2> registers{};
};

alignas(8) Header Vop1Header{};
alignas(8) Header Sop1Header{};
alignas(8) Header DsHeader{};

void Register(Header& header, const std::array<std::uint32_t, 8>& code, const char* what) {
    const auto address = reinterpret_cast<std::uintptr_t>(code.data());
    header.registers = {{{0x008u, static_cast<std::uint32_t>(address >> 8u)}, {0x009u, static_cast<std::uint32_t>(address >> 40u)}}};
    header.shader.file_header = 0x34333231u;
    header.shader.version = 0x18u;
    header.shader.header_size = sizeof(Header);
    header.shader.shader_size = static_cast<std::uint32_t>(sizeof(code));
    header.shader.code = code.data();
    header.shader.type = 1;
    header.shader.user_data = &header.userData;
    header.shader.sh_registers = header.registers.data();
    header.shader.num_sh_registers = static_cast<std::uint8_t>(header.registers.size());
    try {
        AgcDriverRegisterShader_nid_postfix(&header.shader);
    } catch (const std::exception& error) {
        throw std::runtime_error(std::string("registering a pixel program whose first instruction is ") + what + " threw \"" + error.what() + "\"; registration should leave it to be prepared when it is used");
    }
}

}

int main() {
    try {
        {
            const auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
        }
        Register(Sop1Header, UnsupportedSop1, "an unimplemented SOP1 opcode");
        Register(Vop1Header, UnsupportedVop1, "VOP1 opcode 0x7f, which is not implemented");
        Register(DsHeader, UnsupportedDs, "DS opcode 0xc0, which is not implemented");
        AgcDriverShutdown_nid_postfix();
        std::puts("pixel programs that start with an unimplemented SOP1, VOP1 or DS opcode were registered and left to be prepared at use");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        AgcDriverShutdown_nid_postfix();
        return 1;
    }
}
