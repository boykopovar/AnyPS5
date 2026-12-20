#include "prx/libc/include/MonitorxEmulation.hpp"
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace {

int failures = 0;

void ExpectDecode(const char* name, const std::vector<std::uint8_t>& bytes, std::size_t expectedLength, monitorx::Op expectedOp = monitorx::Op::Monitorx) {
    monitorx::Op op = expectedOp == monitorx::Op::Monitorx ? monitorx::Op::Mwaitx : monitorx::Op::Monitorx;
    const std::size_t length = monitorx::Decode(bytes.data(), bytes.size(), &op);
    if (length != expectedLength || (expectedLength != 0 && op != expectedOp)) {
        std::fprintf(stderr, "%s: expected length=%zu, got length=%zu\n", name, expectedLength, length);
        ++failures;
    }
    std::uint64_t rip = 0x100000;
    const bool emulated = monitorx::EmulateRip(bytes.data(), bytes.size(), rip);
    if (expectedLength != 0) {
        if (!emulated || rip != 0x100000 + expectedLength) {
            std::fprintf(stderr, "%s: EmulateRip failed (emulated=%d, rip=0x%llx)\n", name, emulated ? 1 : 0, static_cast<unsigned long long>(rip));
            ++failures;
        }
    } else if (emulated || rip != 0x100000) {
        std::fprintf(stderr, "%s: EmulateRip should not advance invalid encoding\n", name);
        ++failures;
    }
}

}

int main() {
    ExpectDecode("monitorx", {0x0f, 0x01, 0xfa}, 3, monitorx::Op::Monitorx);
    ExpectDecode("mwaitx", {0x0f, 0x01, 0xfb}, 3, monitorx::Op::Mwaitx);
    ExpectDecode("addr32 monitorx", {0x67, 0x0f, 0x01, 0xfa}, 4, monitorx::Op::Monitorx);
    ExpectDecode("addr32 mwaitx", {0x67, 0x0f, 0x01, 0xfb}, 4, monitorx::Op::Mwaitx);
    for (const std::uint8_t seg : {std::uint8_t{0x26}, std::uint8_t{0x2e}, std::uint8_t{0x36}, std::uint8_t{0x3e}, std::uint8_t{0x64}, std::uint8_t{0x65}}) {
        ExpectDecode("segment monitorx", {seg, 0x0f, 0x01, 0xfa}, 4, monitorx::Op::Monitorx);
        ExpectDecode("segment mwaitx", {seg, 0x0f, 0x01, 0xfb}, 4, monitorx::Op::Mwaitx);
    }
    ExpectDecode("rex monitorx", {0x48, 0x0f, 0x01, 0xfa}, 4, monitorx::Op::Monitorx);
    ExpectDecode("fs addr32 rex mwaitx", {0x64, 0x67, 0x41, 0x0f, 0x01, 0xfb}, 6, monitorx::Op::Mwaitx);
    ExpectDecode("trailing bytes ignored", {0x67, 0x0f, 0x01, 0xfa, 0x90, 0xc3}, 4, monitorx::Op::Monitorx);

    std::vector<std::uint8_t> maxLen(12, 0x67);
    maxLen.push_back(0x0f);
    maxLen.push_back(0x01);
    maxLen.push_back(0xfa);
    ExpectDecode("max 15-byte monitorx", maxLen, 15, monitorx::Op::Monitorx);

    std::vector<std::uint8_t> tooLong(13, 0x67);
    tooLong.push_back(0x0f);
    tooLong.push_back(0x01);
    tooLong.push_back(0xfa);
    ExpectDecode("16-byte overlong monitorx", tooLong, 0);

    ExpectDecode("lock monitorx", {0xf0, 0x0f, 0x01, 0xfa}, 0);
    ExpectDecode("lock after 67 monitorx", {0x67, 0xf0, 0x0f, 0x01, 0xfa}, 0);
    ExpectDecode("66 monitorx", {0x66, 0x0f, 0x01, 0xfa}, 0);
    ExpectDecode("f2 mwaitx", {0xf2, 0x0f, 0x01, 0xfb}, 0);
    ExpectDecode("mcommit", {0xf3, 0x0f, 0x01, 0xfa}, 0);
    ExpectDecode("f3 mwaitx", {0xf3, 0x0f, 0x01, 0xfb}, 0);
    ExpectDecode("prefix after rex", {0x48, 0x67, 0x0f, 0x01, 0xfa}, 5, monitorx::Op::Monitorx);
    ExpectDecode("double rex", {0x48, 0x49, 0x0f, 0x01, 0xfa}, 5, monitorx::Op::Monitorx);
    ExpectDecode("lock after rex", {0x48, 0xf0, 0x0f, 0x01, 0xfa}, 0);
    ExpectDecode("f3 after rex", {0x48, 0xf3, 0x0f, 0x01, 0xfa}, 0);
    ExpectDecode("clzero", {0x0f, 0x01, 0xfc}, 0);
    ExpectDecode("rdpru", {0x0f, 0x01, 0xfd}, 0);
    ExpectDecode("rdtscp", {0x0f, 0x01, 0xf9}, 0);
    ExpectDecode("monitor", {0x0f, 0x01, 0xc8}, 0);
    ExpectDecode("mwait", {0x0f, 0x01, 0xc9}, 0);
    ExpectDecode("truncated 2 bytes", {0x0f, 0x01}, 0);
    ExpectDecode("truncated prefixed", {0x67, 0x0f, 0x01}, 0);
    ExpectDecode("empty", {}, 0);

    if (monitorx::Decode(nullptr, 15) != 0) {
        std::fprintf(stderr, "null pointer was accepted\n");
        ++failures;
    }

    if (failures != 0) return 1;
    std::puts("monitorx emulation: all cases passed");
    return 0;
}
