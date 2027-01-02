#include "prx/libSceAgcDriver/Execution/include/Screenshot.hpp"
#include "Decoder/Png.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <random>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

namespace {

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void setScreenshotDirectory(const std::filesystem::path& directory) {
#ifdef _WIN32
    require(_wputenv_s(L"ANYPS5_SCREENSHOTS", directory.wstring().c_str()) == 0, "set ANYPS5_SCREENSHOTS");
#else
    require(::setenv("ANYPS5_SCREENSHOTS", directory.c_str(), 1) == 0, "set ANYPS5_SCREENSHOTS");
#endif
}

void setScreenshotTrigger(const std::filesystem::path& trigger) {
#ifdef _WIN32
    require(_wputenv_s(L"APS5_SCREENSHOT_TRIGGER", trigger.wstring().c_str()) == 0, "set APS5_SCREENSHOT_TRIGGER");
#else
    require(::setenv("APS5_SCREENSHOT_TRIGGER", trigger.c_str(), 1) == 0, "set APS5_SCREENSHOT_TRIGGER");
#endif
}

void triggerRequests(const std::filesystem::path& trigger) {
    const auto create = [&] {
        std::ofstream file(trigger);
        require(file.good(), "create screenshot trigger");
    };
    require(!AgcDriver::Screenshot::Take(), "an absent trigger requests nothing");
    create();
    require(AgcDriver::Screenshot::Take(), "a trigger requests a screenshot");
    require(!std::filesystem::exists(trigger), "the trigger is consumed");
    require(!AgcDriver::Screenshot::Take(), "a consumed trigger is taken once");
    create();
    AgcDriver::Screenshot::Request();
    require(AgcDriver::Screenshot::Take(), "a trigger and a hotkey request merge");
    require(!std::filesystem::exists(trigger) && !AgcDriver::Screenshot::Take(), "merged requests do not leave another screenshot");
    create();
    require(AgcDriver::Screenshot::Take(), "recreating the trigger requests another screenshot");
    std::filesystem::create_directory(trigger);
    bool rejected = false;
    try {
        static_cast<void>(AgcDriver::Screenshot::Take());
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    require(rejected && std::filesystem::is_directory(trigger), "a directory trigger is rejected without removal");
    AgcDriver::Screenshot::Request();
    rejected = false;
    try {
        static_cast<void>(AgcDriver::Screenshot::Take());
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    require(rejected && std::filesystem::is_directory(trigger), "an invalid trigger preserves a pending hotkey request");
    std::filesystem::remove(trigger);
    require(AgcDriver::Screenshot::Take(), "a pending hotkey succeeds after the invalid trigger is removed");
    require(!AgcDriver::Screenshot::Take(), "a recovered hotkey request is consumed once");
#ifdef _WIN32
    create();
    const HANDLE held = ::CreateFileW(trigger.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    require(held != INVALID_HANDLE_VALUE, "hold the trigger open");
    bool aborted = false;
    bool taken = false;
    try {
        taken = AgcDriver::Screenshot::Take();
    } catch (const std::runtime_error&) {
        aborted = true;
    }
    require(::CloseHandle(held) != 0, "release the trigger");
    require(!aborted, "a trigger held open by another process does not abort");
    require(!taken && std::filesystem::exists(trigger), "a trigger that cannot be consumed requests nothing yet");
    require(AgcDriver::Screenshot::Take() && !std::filesystem::exists(trigger), "a released trigger is consumed at the next frame");
#endif
}

std::vector<std::uint8_t> readFile(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    require(file.good(), "open the written screenshot");
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

void requestsMerge() {
    require(!AgcDriver::Screenshot::Take(), "no screenshot is requested at start");
    AgcDriver::Screenshot::Request();
    AgcDriver::Screenshot::Request();
    require(AgcDriver::Screenshot::Take(), "a requested screenshot is taken");
    require(!AgcDriver::Screenshot::Take(), "repeated requests are taken once");
}

void writesRgbPng(const std::filesystem::path& directory) {
    const std::array<std::byte, 8> bgra{std::byte{0x10}, std::byte{0x20}, std::byte{0x30}, std::byte{0x00}, std::byte{0xA0}, std::byte{0xB0}, std::byte{0xC0}, std::byte{0x7F}};
    const auto first = AgcDriver::Screenshot::Write("TEST00001", 2, 1, bgra);
    const auto second = AgcDriver::Screenshot::Write("TEST00001", 2, 1, bgra);
    require(first.parent_path() == directory, "the screenshot is written to ANYPS5_SCREENSHOTS");
    require(first.extension() == ".png" && first.filename().string().starts_with("TEST00001-"), "the screenshot is named after the title ID");
    require(first != second && std::filesystem::exists(second), "a second screenshot does not replace the first");
    const auto image = Decoder::Png::Decode(readFile(first));
    require(image.has_value() && image->width == 2 && image->height == 1, "the screenshot decodes at the frame extent");
    const std::vector<std::uint8_t> expected{0x30, 0x20, 0x10, 0xFF, 0xC0, 0xB0, 0xA0, 0xFF};
    require(image->pixels == expected, "the screenshot holds the frame's colors as opaque RGB");
}

void writesHdrPng(const std::filesystem::path& directory) {
    using AgcDriver::Screenshot::PixelFormat;
    const std::vector<std::uint16_t> expected{0, 32800, 65535, 65535, 60218, 4100, 64, 65535};
    for (const auto format : {PixelFormat::Rgb10Pq, PixelFormat::Bgr10Pq}) {
        const auto pack = [format](std::uint32_t red, std::uint32_t green, std::uint32_t blue) {
            if (format == PixelFormat::Bgr10Pq) std::swap(red, blue);
            return red | (green << 10u) | (blue << 20u);
        };
        const std::array words{pack(0, 512, 1023), pack(940, 64, 1) | 0x80000000u};
        const auto path = AgcDriver::Screenshot::Write("HDRTEST01", 2, 1, std::as_bytes(std::span(words)), format);
        require(path.parent_path() == directory, "the HDR screenshot is written to ANYPS5_SCREENSHOTS");
        const auto png = readFile(path);
        const auto header = Decoder::Png::ParseHeader(png);
        require(header && header->width == 2 && header->height == 1 && header->bitDepth == 16 &&
                header->colorType == Decoder::Png::ColorType::Rgb && !header->hasTransparency, "the HDR screenshot is a 16-bit RGB PNG");
        constexpr std::array<std::uint8_t, 12> cicp{0, 0, 0, 4, 'c', 'I', 'C', 'P', 9, 16, 0, 1};
        require(png.size() >= 49 && std::equal(cicp.begin(), cicp.end(), png.begin() + 33), "the HDR screenshot declares full-range BT.2100 PQ before IDAT");
        const auto crc = (std::uint32_t{png[45]} << 24u) | (std::uint32_t{png[46]} << 16u) | (std::uint32_t{png[47]} << 8u) | png[48];
        require(Decoder::Png::CheckChunkCrc(std::span(png).subspan(37, 8), crc), "the HDR metadata CRC is valid");
        require(Decoder::Png::DecodeRgba16(png) == expected, "the HDR screenshot preserves all 10-bit RGB sample values");
    }
    std::puts("HDR_PNG_WRITER both packed formats, BT.2100 PQ metadata and 16-bit samples passed");
}

void concurrentWritesClaimUniquePaths() {
    constexpr std::size_t writerCount = 32;
    constexpr int attempts = 20;
    const std::array<std::byte, 4> bgra{std::byte{0x10}, std::byte{0x20}, std::byte{0x30}, std::byte{0x00}};
    for (int attempt = 0; attempt < attempts; ++attempt) {
        std::atomic<std::size_t> ready{0};
        std::atomic<bool> start{false};
        std::array<std::filesystem::path, writerCount> paths;
        std::array<std::thread, writerCount> writers;
        for (std::size_t index = 0; index < writerCount; ++index) {
            writers[index] = std::thread([&, index] {
                ready.fetch_add(1, std::memory_order_release);
                while (!start.load(std::memory_order_acquire)) std::this_thread::yield();
                paths[index] = AgcDriver::Screenshot::Write("RACE00001", 1, 1, bgra);
            });
        }
        while (ready.load(std::memory_order_acquire) != writerCount) std::this_thread::yield();
        start.store(true, std::memory_order_release);
        for (auto& writer : writers) writer.join();
        std::sort(paths.begin(), paths.end());
        require(std::adjacent_find(paths.begin(), paths.end()) == paths.end(), "concurrent screenshots claim unique paths");
    }
}

void rejectsInvalidFrames() {
    const std::array<std::byte, 4> pixel{};
    const auto rejects = [](auto write) {
        try {
            write();
        } catch (const std::invalid_argument&) {
            return true;
        }
        return false;
    };
    require(rejects([&] { AgcDriver::Screenshot::Write("TEST00001", 2, 1, pixel); }), "a frame smaller than its extent is rejected");
    require(rejects([&] { AgcDriver::Screenshot::Write("TEST00001", 0, 1, {}); }), "an empty frame is rejected");
    require(rejects([&] { AgcDriver::Screenshot::Write("", 1, 1, pixel); }), "an empty title ID is rejected");
}

}

int main(int argc, char** argv) try {
    require(argc == 1 || (argc == 2 && std::string(argv[1]) == "trigger"), "usage: agc_screenshot_tests [trigger]");
    const auto root = std::filesystem::temp_directory_path() / ("anyps5_screenshot-" + std::to_string(std::random_device{}()));
    const auto directory = root / std::filesystem::path(u8"nested-a\u00e7\u00e3o-\u65e5\u672c");
    std::filesystem::remove_all(root);
    setScreenshotDirectory(directory);
    const auto trigger = root / std::filesystem::path(u8"capture-a\u00e7\u00e3o-\u65e5\u672c.request");
    setScreenshotTrigger(argc == 2 ? trigger : std::filesystem::path{});
    requestsMerge();
    if (argc == 2) {
        std::filesystem::create_directories(root);
        triggerRequests(trigger);
    } else {
        writesRgbPng(directory);
        writesHdrPng(directory);
        concurrentWritesClaimUniquePaths();
        rejectsInvalidFrames();
    }
    std::filesystem::remove_all(root);
    std::cout << "agc screenshot tests passed\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
