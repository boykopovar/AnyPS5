#include "prx/libSceAgcDriver/Execution/include/Driver/Synchronization/LabelWriters.hpp"
#include <array>
#include <cstdio>

int main() {
    using AgcDriver::DriverDetail::LabelWriters;
    LabelWriters writers;
    std::array<std::uint64_t, LabelWriters::Ways + 1> addresses{};
    std::size_t found = 0;
    for (std::uint64_t candidate = 4; found < addresses.size(); candidate += 4) {
        if (LabelWriters::SetOf(candidate) == LabelWriters::SetOf(4)) addresses[found++] = candidate;
    }

    const std::array<std::byte, 4> value{std::byte{0x33}};
    for (std::size_t i = 0; i < LabelWriters::Ways; ++i) writers.Note(addresses[i], value, static_cast<std::uint32_t>(i));
    for (std::size_t i = 0; i < LabelWriters::Ways; ++i) {
        const auto writer = writers.Find(addresses[i]);
        if (!writer || writer->queue != i || writer->value != 0x33 || writers.Evictions() != 0) {
            std::fputs("Colliding label writes must retain their exact address, value and queue.\n", stderr);
            return 1;
        }
    }

    writers.Note(addresses[0], value, 0x20);
    writers.Note(addresses.back(), value, 0x21);
    const auto refreshed = writers.Find(addresses[0]);
    const auto newest = writers.Find(addresses.back());
    if (!refreshed || refreshed->queue != 0x20 || !newest || newest->queue != 0x21 || writers.Find(addresses[1]) || writers.Evictions() != 1) {
        std::fputs("Overflow must evict only the least recently written label in a set.\n", stderr);
        return 1;
    }
}
