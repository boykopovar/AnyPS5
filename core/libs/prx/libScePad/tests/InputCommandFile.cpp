#include "prx/libScePad/include/ControllerAssignment.hpp"
#include "prx/libScePad/include/InputCommandFile.hpp"
#include "prx/libScePad/include/PadAudioHapticQueue.hpp"
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string_view>
#include <thread>

#ifndef _WIN32
#include <cerrno>
#include <cstdlib>
#include <fcntl.h>
#include <new>
#include <utility>

static thread_local bool failNextAllocation = false;

void* operator new(std::size_t size) {
    if (std::exchange(failNextAllocation, false)) throw std::bad_alloc();
    if (void* memory = std::malloc(size == 0 ? 1 : size)) return memory;
    throw std::bad_alloc();
}

void operator delete(void* memory) noexcept {
    std::free(memory);
}

void operator delete(void* memory, std::size_t) noexcept {
    std::free(memory);
}
#endif

void Check(bool condition) {
    if (!condition) throw std::runtime_error("input command assertion failed");
}

template <typename Exception, typename Fn>
void CheckThrows(Fn&& fn) {
    bool threw = false;
    try {
        fn();
    } catch (const Exception&) {
        threw = true;
    }
    Check(threw);
}

void CheckControllerAssignment() {
    const std::array<bool, Pad::ControllerAssignmentSlots> allFalse{};
    {
        Pad::ControllerAssignment assignment;
        Check(assignment.SelectSlot("", allFalse) == 0);
        assignment.Connect(0, "");
        Check(assignment.SelectSlot("", allFalse) == 1);
        Check(assignment.SelectSlot("ser-2", allFalse) == 1);

        CheckThrows<std::runtime_error>([&]() { assignment.Connect(0, "ser-1"); });
        CheckThrows<std::runtime_error>([&]() { assignment.Connect(0, ""); });
        Check(assignment.SelectSlot("", allFalse) == 1);

        assignment.Connect(1, "");
        Check(assignment.SelectSlot("", allFalse) == 2);
        assignment.Disconnect(0);
        Check(assignment.SelectSlot("", allFalse) == 0);
        Check(assignment.SelectSlot("ser-2", allFalse) == 0);
        assignment.Disconnect(1);
    }
    {
        Pad::ControllerAssignment assignment;
        assignment.Connect(0, "ser-1");
        CheckThrows<std::runtime_error>([&]() { assignment.Connect(0, "ser-2"); });
        CheckThrows<std::runtime_error>([&]() { assignment.Connect(1, "ser-1"); });
        Check(assignment.SelectSlot("ser-1", allFalse) == -1);
        Check(assignment.SelectSlot("ser-2", allFalse) == 1);

        assignment.Connect(1, "ser-2");
        Check(assignment.SelectSlot("ser-2", allFalse) == -1);
        assignment.Disconnect(0);
        Check(assignment.SelectSlot("ser-1", allFalse) == 0);
        assignment.Connect(0, "ser-1");
        assignment.Disconnect(1);
        Check(assignment.SelectSlot("ser-2", allFalse) == 1);
    }
    {
        Pad::ControllerSerials configured{};
        configured[1] = "reserved-1";
        Pad::ControllerAssignment assignment(configured);

        CheckThrows<std::runtime_error>([&]() { assignment.Connect(1, "wrong-serial"); });
        CheckThrows<std::runtime_error>([&]() { assignment.Connect(1, ""); });
        Check(assignment.SelectSlot("reserved-1", allFalse) == 1);

        CheckThrows<std::runtime_error>([&]() { assignment.Connect(0, "reserved-1"); });
        Check(assignment.SelectSlot("reserved-1", allFalse) == 1);
        Check(assignment.SelectSlot("other", allFalse) == 0);

        assignment.Connect(1, "reserved-1");
        Check(assignment.SelectSlot("reserved-1", allFalse) == -1);
        assignment.Disconnect(1);
        Check(assignment.SelectSlot("reserved-1", allFalse) == 1);
        assignment.Connect(1, "reserved-1");
        Check(assignment.SelectSlot("reserved-1", allFalse) == -1);
    }
    {
        Pad::ControllerAssignment assignment;
        CheckThrows<std::out_of_range>([&]() { assignment.Connect(-1, "ser-1"); });
        CheckThrows<std::out_of_range>([&]() {
            assignment.Connect(static_cast<int>(Pad::ControllerAssignmentSlots), "ser-1");
        });
        assignment.Disconnect(-1);
        assignment.Disconnect(static_cast<int>(Pad::ControllerAssignmentSlots));
        Check(assignment.SelectSlot("ser-1", allFalse) == 0);
    }
}

#ifndef _WIN32
void CheckReadAllocationFailure(const std::filesystem::path& path) {
    std::ofstream(path) << "1 0 300\n";
    Pad::InputCommandFile input(path);
    std::ofstream(path) << "APS5_PAD_TIMELINE 1 2 1\n0 300 16384\n";
    std::FILE* probe = Pad::Detail::OpenInputCommandFile(path);
    Check(probe != nullptr);
    const int descriptor = fileno(probe);
    Check(std::fclose(probe) == 0 && descriptor >= 0);

    bool threw = false;
    failNextAllocation = true;
    try {
        input.Poll(0);
    } catch (const std::bad_alloc&) {
        threw = true;
    }
    failNextAllocation = false;
    Check(threw);
    if (fcntl(descriptor, F_GETFD) != -1 || errno != EBADF)
        throw std::runtime_error("command file descriptor leaked after buffering threw");
    Check(input.Buttons(100000) == 16384);
}
#endif

int main() {
    const auto path = std::filesystem::temp_directory_path() /
        ("anyps5-pad-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    const auto write = [&](const std::string& text) { std::ofstream(path) << text; };
    try {
        write("1 16384 300\n");
#ifdef _WIN32
        {
            std::FILE* reader = Pad::Detail::OpenInputCommandFile(path);
            Check(reader != nullptr);
            auto replacement = path;
            replacement += L".next";
            std::ofstream(replacement) << "2 8 300\n";
            Check(::ReplaceFileW(path.c_str(), replacement.c_str(), nullptr, 0, nullptr, nullptr) != 0);
            char old[16]{};
            Check(std::fgets(old, sizeof(old), reader) != nullptr);
            Check(std::string_view(old).starts_with("1 16384 300"));
            Check(std::fclose(reader) == 0);
            write("1 16384 300\n");
        }
#endif
        Pad::InputCommandFile input(path);
        Check(input.Buttons(0) == 0);
        write("APS5_PAD_TIMELINE 1 2 3\n200 100 18432\n500 200 16\n800 100 0\n");
        Check(input.Buttons(100000) == 0);
        Check(input.Buttons(299999) == 0);
        Check(input.Buttons(300000) == 18432);
        Check(input.Buttons(399999) == 18432);
        Check(input.Buttons(400000) == 0);
        Check(input.Buttons(600000) == 16);
        Check(input.Buttons(800000) == 0);
        Check(input.Buttons(1100000) == 0);
        write("APS5_PAD_TIMELINE 1 3 2\n0 500 32768\n300 100 16\n");
        Check(input.Buttons(1200000) == 0);
        write("APS5_PAD_TIMELINE 1 3 2\n0 500 32768\n600 100 16\n");
        Check(input.Buttons(1300000) == 32768);
        write("APS5_PAD_TIMELINE 1 4 1\n0 6000 16\n");
        Check(input.Buttons(1400000) == 32768);
        write("APS5_PAD_TIMELINE 1 4 1\n0 500 16\nextra\n");
        Check(input.Buttons(1500000) == 32768);
        write("APS5_PAD_TIMELINE 1 4 2\n0 100 16\n");
        Check(input.Buttons(1600000) == 32768);
        write("APS5_PAD_TIMELINE 2 4 1\n0 100 16\n");
        Check(input.Buttons(1700000) == 32768);
        Check(input.Buttons(1800000) == 0);
        write("4 8 200\n");
        Check(input.Buttons(1900000) == 8);
        Check(input.Buttons(2100000) == 0);
        write("3 16 200\n");
        Check(input.Buttons(2200000) == 0);
        write("5 0 1\n");
        Check(input.Buttons(2300000) == 0);
        const std::string bad[] = {
            "APS5_PAD_TIMELINE 1 6 0\n", "APS5_PAD_TIMELINE 1 6 4097\n",
            "APS5_PAD_TIMELINE 1 6 1\n0 1 1\n", "APS5_PAD_TIMELINE 1 6 1\n-1 1 16\n",
            "APS5_PAD_TIMELINE 1 6 1\n3600000 1 16\n",
            "APS5_PAD_TIMELINE 1 18446744073709551616 1\n0 1 16\n",
            "APS5_PAD_TIMELINE 1 6 1\n18446744073709551615 1 16\n",
            "APS5_PAD_TIMELINE 1 6 1\n0 1 4294967296\n"
        };
        std::uint64_t clock = 2400000;
        for (const auto& text : bad) {
            write(text);
            Check(input.Buttons(clock) == 0);
            clock += 100000;
        }
        write("APS5_PAD_TIMELINE 1 6 1\n3599999 1 16384\n");
        Check(input.Buttons(clock) == 0);
        Check(input.Buttons(clock + 3599999000ull) == 16384);
        Check(input.Buttons(clock + 3600000000ull) == 0);
        write("APS5_PAD_TIMELINE 1 7 1\n0 100 16\n");
        const auto maximum = std::numeric_limits<std::uint64_t>::max();
        Check(input.Buttons(maximum - 10) == 16);
        Check(input.Buttons(maximum) == 16);
        Pad::InputCommandFile stale(path);
        Check(stale.Buttons(0) == 0);
        Pad::InputCommandFile disabled(std::filesystem::path{});
        Check(disabled.Buttons(0) == 0);
        write("10 16384 300 0 255 128 64\n");
        Pad::InputCommandFile sticks(path);
        Check(sticks.Poll(0) == Pad::InputCommandFile::Input{});
        write("11 16 200 0 255 128 64\n");
        Check(sticks.Poll(100000) == Pad::InputCommandFile::Input{16, true, {0, 255, 128, 64}});
        write("12 16 200 0 256 128 64\n");
        Check(sticks.Poll(200000) == Pad::InputCommandFile::Input{16, true, {0, 255, 128, 64}});
        Check(sticks.Poll(300000) == Pad::InputCommandFile::Input{});
        write("12 16 200 0 255 128 64 1\n");
        Check(sticks.Poll(400000) == Pad::InputCommandFile::Input{});
        write("APS5_PAD_TIMELINE 1 12 1\n0 500 16384\n");
        Check(sticks.Poll(500000) == Pad::InputCommandFile::Input{16384});
        write("13 8 200 255 0 64 128\n");
        Check(sticks.Poll(600000) == Pad::InputCommandFile::Input{8, true, {255, 0, 64, 128}});
        write("14 16 100\n");
        Check(sticks.Poll(700000) == Pad::InputCommandFile::Input{16});
        Check(sticks.Poll(800000) == Pad::InputCommandFile::Input{});
        write("15 2113536 100 0 255 128 64\n");
        Check(sticks.Poll(900000) == Pad::InputCommandFile::Input{16384, true, {0, 255, 128, 64}, true, false});
        Check(sticks.Poll(1000000) == Pad::InputCommandFile::Input{});
        write("APS5_PAD_TIMELINE 1 16 3\n0 100 2113536\n100 100 4194304\n200 100 6291456\n");
        Check(sticks.Poll(1100000) == Pad::InputCommandFile::Input{16384, false, {}, true, false});
        Check(sticks.Poll(1200000) == Pad::InputCommandFile::Input{0, false, {}, false, true});
        Check(sticks.Poll(1300000) == Pad::InputCommandFile::Input{0, false, {}, true, true});
        Check(sticks.Poll(1400000) == Pad::InputCommandFile::Input{});
        write("APS5_PAD_TIMELINE 1 17 2\n0 100 0 255 128 64 0\n100 100 16384\n");
        Check(sticks.Poll(1500000) == Pad::InputCommandFile::Input{0, true, {255, 128, 64, 0}});
        Check(sticks.Poll(1600000) == Pad::InputCommandFile::Input{16384});
        Check(sticks.Poll(1700000) == Pad::InputCommandFile::Input{});
        for (const char* row : {"0 100 0 255\n", "0 100 0 255 128 64\n", "0 100 0 255 128 64 0 1\n", "0 100 0 256 128 64 0\n", "0 100 0 255 128 64 x\n"}) {
            write(std::string("APS5_PAD_TIMELINE 1 18 1\n") + row);
            Check(sticks.Poll(1800000) == Pad::InputCommandFile::Input{});
        }
        write("APS5_PAD_TIMELINE 1 19 1\n0+100+8+0+255+128+64\n");
        Check(sticks.Poll(1900000) == Pad::InputCommandFile::Input{8, true, {0, 255, 128, 64}});
        write("APS5_PAD_TIMELINE 1 17 1\n0 100 8388608\n");
        Check(sticks.Poll(1500000) == Pad::InputCommandFile::Input{});
        std::string terminators(1, '\0');
#ifdef _WIN32
        terminators.push_back('\x1a');
#endif
        for (const auto& pulse : {std::string("2000 16384 300"),
                                  std::string("2000 0 300 0 255 128 128"),
                                  std::string("2000 0 300 touch(100,200,3,1)")}) {
            for (const char terminator : terminators) {
                write(pulse + terminator + "-ignored\n");
                Pad::InputCommandFile terminated(path);
                write("1000 64 300\n");
                Check(terminated.Buttons(0) == 0);
                write("2001 64 300\n");
                Check(terminated.Buttons(100000) == 64);
            }
        }
        write(std::string("2000 16384 300") + '\0' + std::string(114, ' ') + '\n');
        Pad::InputCommandFile overlong(path);
        write("1 64 300\n");
        Check(overlong.Buttons(0) == 64);
        write("APS5_PAD_TIMELINE 1 20 1\n0 100 16\nextra\n");
        Check(sticks.Poll(2000000) == Pad::InputCommandFile::Input{});
        write("APS5_PAD_TIMELINE 1 21 1\n0 100 16\n   \r\n\n");
        Check(sticks.Poll(2100000) == Pad::InputCommandFile::Input{16});
        Check(sticks.Poll(2200000) == Pad::InputCommandFile::Input{});
        {
            std::atomic<bool> stop{false};
            std::atomic<std::uint64_t> sequence{22};
            std::thread writer([&]() {
                while (!stop.load(std::memory_order_relaxed)) {
                    const auto n = sequence.fetch_add(1, std::memory_order_relaxed);
                    const auto text = "APS5_PAD_TIMELINE 1 " + std::to_string(n) + " 2\n0 100 16\n100 100 16384\n";
                    std::ofstream(path, std::ios::trunc) << text;
                }
            });
            try {
                for (std::uint64_t at = 0; at < 200000; at += 1000) sticks.Poll(2300000 + at);
            } catch (...) {
                stop.store(true);
                writer.join();
                Check(false);
            }
            stop.store(true);
            writer.join();
        }
        {
            std::string big("APS5_PAD_TIMELINE 1 31 4096\n");
            for (int row = 0; row < 4096; ++row) big += std::to_string(row) + " 1 16384 255 255 255 255\n";
            write("30 1 300\n");
            Pad::InputCommandFile capped(path);
            write(big);
            Check(capped.Buttons(100000) == 0);
        }
        write(std::string(112, ' ') + "2000 16384 300\n");
        Pad::InputCommandFile longest(path);
        Check(longest.Buttons(0) == 0);
        write(std::string(112, ' ') + "2001 16384 300\n");
        Check(longest.Buttons(100000) == 16384);
        write(std::string(113, ' ') + "2000 16384 300\n");
        Pad::InputCommandFile overlongFirst(path);
        write(std::string(113, ' ') + "2001 16384 300\n");
        Check(overlongFirst.Buttons(100000) == 0);
        for (unsigned y : {942u, 943u, 1079u}) {
            write("1 0 300\n");
            Pad::InputCommandFile touch(path);
            write("2 0 300 touch(1919," + std::to_string(y) + ",127,1)\n");
            const auto contact = touch.Poll(0);
            Check(contact.hasTouch && contact.touchX == 1919 && contact.touchY == y && contact.touchId == 127 && contact.touchActive);
            write("3 0 300 touch(1919,1080,127,1)\n");
            Check(touch.Poll(100000) == contact);
            write("3 0 300 touch(1919," + std::to_string(y) + ",127,0)\n");
            const auto lifted = touch.Poll(200000);
            Check(lifted.hasTouch && lifted.touchY == y && lifted.touchId == 127 && !lifted.touchActive);
        }
        {
            constexpr std::uint64_t capacity = PadAudioHapticQueue::MaxBlocksPerSource;
            PadAudioHapticQueue queue;
            for (std::uint64_t i = 0; i <= capacity; ++i) {
                const std::uint8_t large = i == 0 ? 11 : (i == 1 ? 22 : (i == capacity ? 33 : 44));
                const std::uint8_t small = i == 0 ? 55 : (i == 1 ? 66 : (i == capacity ? 77 : 88));
                queue.Queue(1, i, i + 1, large, small);
            }
            Check(queue.Read(0) == std::array<std::uint8_t, 2>{0, 0});
            Check(queue.Read(1) == std::array<std::uint8_t, 2>{22, 66});
            Check(queue.Read(capacity) == std::array<std::uint8_t, 2>{33, 77});
        }
#ifndef _WIN32
        CheckReadAllocationFailure(path);
#endif
        CheckControllerAssignment();
        std::filesystem::remove(path);
        std::cout << "Controller timeline runtime cases passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::filesystem::remove(path);
        std::cerr << error.what() << '\n';
        return 1;
    }
}
