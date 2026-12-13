#include "prx/libc/libc.hpp"
#include "prx/libc/include/Api.hpp"

#include <array>
#include <bit>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

namespace {

void Require(bool condition, const char* message) {
    if (condition) {
        return;
    }
    std::fprintf(stderr, "%s\n", message);
    std::abort();
}

GuestSigaction activeSigaction{};

int APS5_VABI RecordSigaction(int signal, const GuestSigaction* replacement, GuestSigaction* previous) {
    if (signal != 30) {
        return -1;
    }
    if (previous != nullptr) {
        *previous = activeSigaction;
    }
    if (replacement != nullptr) {
        activeSigaction = *replacement;
    }
    return 0;
}

bool SameSigaction(const GuestSigaction& left, const GuestSigaction& right) {
    return left.handler == right.handler &&
           left.flags == right.flags &&
           left.mask.bits[0] == right.mask.bits[0] &&
           left.mask.bits[1] == right.mask.bits[1] &&
           left.mask.bits[2] == right.mask.bits[2] &&
           left.mask.bits[3] == right.mask.bits[3];
}

void VerifySigvecEfaultRollback() {
    const GuestSigaction initial{
        0x12345678ull,
        0x5,
        {{0x11223344u, 0x55667788u, 0x99aabccdu, 0xeeff0011u}},
    };
    activeSigaction = initial;
    RegisterSigvec_nid_no_patch(&RecordSigaction);

    const GuestSignalVector replacement{
        0xabcdef01ull,
        std::bit_cast<int>(0x80000003u),
        0x1,
    };
    *__error_nid_postfix() = 0;
    Require(sigvec_nid_disambig1(30, &replacement, reinterpret_cast<GuestSignalVector*>(0x10)) == -1,
            "sigvec must fail when previous points to an unwritable address");
    Require(*__error_nid_postfix() == 14,
            "sigvec must set EFAULT when previous copy-out fails");
    Require(SameSigaction(activeSigaction, initial),
            "sigvec must restore the initial sigaction including all four mask words on EFAULT");

    GuestSignalVector previous{};
    *__error_nid_postfix() = 0;
    Require(sigvec_nid_disambig1(30, &replacement, &previous) == 0,
            "sigvec must succeed with a writable previous vector");
    Require(previous.handler == initial.handler &&
                previous.mask == std::bit_cast<int>(initial.mask.bits[0]) &&
                previous.flags == (initial.flags ^ 2),
            "sigvec must populate previous with the prior disposition and inverted restart flag");
    const GuestSigaction expected{
        replacement.handler,
        replacement.flags ^ 2,
        {{static_cast<std::uint32_t>(replacement.mask), 0u, 0u, 0u}},
    };
    Require(SameSigaction(activeSigaction, expected),
            "sigvec must update the active sigaction with inverted restart flag and zeroed upper mask words");

    RegisterSigvec_nid_no_patch(nullptr);
}

}

int main() {
    std::array<unsigned char, 24> shortString{8, 'a', 'b', 0, 'c'};
    LibcException::ExceptionObject complete{};
    _ZNSt13runtime_errorC1ERKNSt3__112basic_stringIcNS0_11char_traitsIcEENS0_9allocatorIcEEEE_nid_postfix(
        &complete, shortString.data());
    shortString.fill(0);
    Require(std::strcmp(_ZNKSt13runtime_error4whatEv_nid_postfix(&complete), "ab") == 0,
            "complete constructor must copy the short string up to its embedded zero");
    _ZNSt13runtime_errorD1Ev_nid_postfix(&complete);

    constexpr char Original[] = "An exception diagnostic from a long guest string";
    std::array<char, 64> longText{};
    std::memcpy(longText.data(), Original, sizeof(Original));
    const std::array<std::uint64_t, 3> longString{
        longText.size() | 1u, sizeof(Original) - 1, reinterpret_cast<std::uintptr_t>(longText.data()),
    };
    LibcException::ExceptionObject base{};
    _ZNSt13runtime_errorC2ERKNSt3__112basic_stringIcNS0_11char_traitsIcEENS0_9allocatorIcEEEE_nid_postfix(
        &base, longString.data());
    longText.fill('x');
    Require(std::strcmp(_ZNKSt13runtime_error4whatEv_nid_postfix(&base), Original) == 0,
            "base constructor must own the long diagnostic independently of the guest string");
    _ZNSt13runtime_errorD2Ev_nid_postfix(&base);

    LibcException::ExceptionObject invalid{};
    const std::array<unsigned char, 24> invalidShort{46};
    bool rejected = false;
    try {
        _ZNSt13runtime_errorC1ERKNSt3__112basic_stringIcNS0_11char_traitsIcEENS0_9allocatorIcEEEE_nid_postfix(
            &invalid, invalidShort.data());
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    Require(rejected, "constructor must reject an invalid short-string length");
    VerifySigvecEfaultRollback();
    std::puts("libc++ runtime_error string constructor ABI checks passed");
    return 0;
}
