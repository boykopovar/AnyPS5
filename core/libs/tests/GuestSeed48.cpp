#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstdint>
#include <cstdio>
#include <stdexcept>
#include <string>

static int failures = 0;

static void Require(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "%s\n", message);
        ++failures;
    }
}

template<typename TCall>
static void RequireGuestFault(TCall call, const char* name, const char* message) {
    *__error_nid_postfix() = 71;
    try {
        call();
    } catch (const std::runtime_error& error) {
        const std::string text = error.what();
        Require(text.starts_with(name) && text.find("faults on") != std::string::npos && *__error_nid_postfix() == 71, message);
        return;
    }
    Require(false, message);
}

static bool SeedIs(const std::uint16_t* seed, std::uint16_t low, std::uint16_t middle, std::uint16_t high) {
    return seed[0] == low && seed[1] == middle && seed[2] == high;
}

int main() {
    srand48_nid_postfix(0x12345678);
    Require(drand48_nid_postfix() == 0xb85403f4p-32, "drand48 did not advance the seeded state");

    const std::uint16_t replacement[3] = {0x1111, 0x2222, 0x3333};
    std::uint16_t* installed = seed48_nid_postfix(replacement);
    Require(installed != replacement, "seed48 returned the caller's replacement buffer");
    Require(SeedIs(installed, 0x1111, 0x2222, 0x3333), "seed48 did not return the new seed");
    Require(drand48_nid_postfix() == 0x14f99d82p-32, "seed48 did not install the new seed");
    Require(SeedIs(installed, 0x1111, 0x2222, 0x3333), "seed48 returned the live state rather than a copy");

    std::uint16_t* const again = seed48_nid_postfix(installed);
    Require(again == installed && SeedIs(again, 0x1111, 0x2222, 0x3333), "seed48 did not reuse its buffer when given it as input");
    Require(drand48_nid_postfix() == 0x14f99d82p-32, "seed48 did not restart from its returned seed");

    const std::uint16_t parameters[7] = {1, 0, 0, 3, 0, 0, 5};
    lcong48_nid_postfix(parameters);
    const std::uint16_t resetSeed[3] = {0x4444, 0x5555, 0x6666};
    installed = seed48_nid_postfix(resetSeed);
    Require(SeedIs(installed, 0x4444, 0x5555, 0x6666), "seed48 did not return the new seed after lcong48");
    Require(drand48_nid_postfix() == 0x7b5ed753p-32, "seed48 did not restore the default multiplier and addend");

    const std::uint16_t before[3] = {0x0123, 0x4567, 0x89ab};
    seed48_nid_postfix(before);
    RequireGuestFault([] { seed48_nid_postfix(nullptr); }, "seed48_nid_postfix", "seed48 did not fault on a null seed");
    RequireGuestFault([] { lcong48_nid_postfix(nullptr); }, "lcong48_nid_postfix", "lcong48 did not fault on null parameters");
    RequireGuestFault([] { seed48_nid_postfix(reinterpret_cast<const std::uint16_t*>(0x10)); }, "seed48_nid_postfix", "seed48 did not fault on an unreadable seed");
    RequireGuestFault([] { lcong48_nid_postfix(reinterpret_cast<const std::uint16_t*>(0x10)); }, "lcong48_nid_postfix", "lcong48 did not fault on unreadable parameters");
    std::uint16_t expected[3] = {0x0123, 0x4567, 0x89ab};
    const double next = erand48_nid_postfix(expected);
    Require(drand48_nid_postfix() == next, "a faulting call changed the shared seed or parameters");

    if (failures != 0) return 1;
    std::puts("seed48 new-seed contract passed");
    return 0;
}
