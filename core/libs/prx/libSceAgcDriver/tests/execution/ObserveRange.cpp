#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <deque>
#include <iostream>
#include <random>
#include <span>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace AgcDriver::DriverDetail {

struct DriverTestAccess {
    static void Foreign(Driver& driver, std::uint64_t begin, std::uint64_t end) { driver.noteForeignWriter(begin, end, 0); }
    static void Range(Driver& driver, std::uint64_t address, std::span<const std::byte> before) { driver.observeRange(address, before); }
    static void Dword(Driver& driver, std::uint64_t address, bool unchanged) { driver.observeDword(address, unchanged); }
    static const std::unordered_map<std::uint64_t, DwordEvidence>& Evidence(const Driver& driver) { return driver.dwordEvidence; }
    static std::uint64_t Unchanged(const Driver& driver) { return driver.observedUnchanged.load(); }
    static std::uint64_t Changed(const Driver& driver) { return driver.observedChanged.load(); }
};

}

namespace {

using AgcDriver::DriverDetail::Driver;
using AgcDriver::DriverDetail::DriverTestAccess;
using AgcDriver::DriverDetail::DwordEvidence;
using T = DriverTestAccess;

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

struct Model {
    struct Writer {
        std::uint64_t begin, end;
    };
    std::deque<Writer> ring;
    std::unordered_map<std::uint64_t, DwordEvidence> evidence;
    std::uint64_t unchanged = 0, changed = 0, clears = 0;

    void Foreign(std::uint64_t begin, std::uint64_t end) {
        if (end <= begin) return;
        ring.push_back({begin, end});
        while (ring.size() > AgcDriver::DriverDetail::WrittenBufferRing) ring.pop_front();
    }

    void Dword(std::uint64_t address, bool same) {
        (same ? unchanged : changed) += 1;
        if (evidence.size() >= AgcDriver::DriverDetail::DwordEvidenceEntries && !evidence.contains(address)) {
            evidence.clear();
            ++clears;
        }
        auto& entry = evidence[address];
        std::uint64_t program = 0, begin = 0, end = 0;
        for (auto it = ring.rbegin(); it != ring.rend(); ++it) {
            if (address < it->end && it->begin < address + 4) {
                begin = it->begin;
                end = it->end;
                break;
            }
        }
        if (program != entry.program || begin != entry.begin || end != entry.end) entry = DwordEvidence{0, 0, program, begin, end};
        if (!same) {
            entry.streak = 0;
            ++entry.changed;
        } else if (entry.streak < (1u << 30u)) {
            ++entry.streak;
        }
    }
};

void Agree(const Model& model, const Driver& driver, const std::string& where) {
    const auto& actual = T::Evidence(driver);
    Require(actual.size() == model.evidence.size(), "the evidence table size differs " + where);
    for (const auto& [address, expected] : model.evidence) {
        const auto found = actual.find(address);
        Require(found != actual.end(), "an evidence entry is missing " + where);
        const auto& entry = found->second;
        Require(entry.streak == expected.streak && entry.changed == expected.changed && entry.program == expected.program && entry.begin == expected.begin && entry.end == expected.end, "an evidence entry differs " + where);
    }
    Require(T::Unchanged(driver) == model.unchanged && T::Changed(driver) == model.changed, "the observation counters differ " + where);
}

void ObservationsAgree() {
    auto& driver = Driver::Get();
    Model model;
    constexpr std::size_t Bytes = 1u << 20;
    std::vector<std::byte> memory(Bytes + 64);
    std::mt19937_64 rng(7);
    for (auto& byte : memory) byte = static_cast<std::byte>(rng());
    const auto base = reinterpret_cast<std::uint64_t>(memory.data());
    const auto pick = [&](std::uint64_t bound) { return bound == 0 ? std::uint64_t{0} : rng() % bound; };
    std::vector<std::byte> before;
    for (std::uint64_t step = 0; step < 2500; ++step) {
        const auto roll = pick(10);
        if (roll < 2) {
            const auto begin = base + pick(Bytes);
            const auto end = begin + 1 + pick(roll == 0 ? 64 : 8192);
            T::Foreign(driver, begin, end);
            model.Foreign(begin, end);
        } else if (roll < 3) {
            const auto address = base + pick(Bytes);
            const bool same = pick(2) != 0;
            T::Dword(driver, address, same);
            model.Dword(address, same);
        } else {
            const std::size_t length = step % 400 == 399 ? 65536 : pick(5) == 0 ? pick(70) : 4 * (1 + pick(64));
            const auto offset = step % 400 == 399 ? (step / 400 % 8) * 65536 : pick(Bytes - length);
            const auto address = base + offset;
            before.assign(memory.begin() + offset, memory.begin() + offset + length);
            const auto flips = pick(4);
            for (std::uint64_t flip = 0; flip < flips * (length / 16 + 1) && !before.empty(); ++flip) before[pick(length)] ^= std::byte{1};
            T::Range(driver, address, before);
            for (std::size_t at = 0; at + 4 <= length; at += 4) model.Dword(address + at, std::memcmp(before.data() + at, memory.data() + offset + at, 4) == 0);
        }
        if (step % 250 == 0 || step % 400 == 399) Agree(model, driver, "at step " + std::to_string(step));
    }
    Agree(model, driver, "at the end");
    Require(model.clears > 0, "the observation test did not pass the evidence limit");
}

}

int main() {
    try {
        ObservationsAgree();
        std::cout << "Range observations matched the per dword model, including writer changes and table clears\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
