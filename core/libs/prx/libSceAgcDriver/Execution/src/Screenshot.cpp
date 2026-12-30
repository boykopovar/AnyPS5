#include "prx/libSceAgcDriver/Execution/include/Screenshot.hpp"
#include "Decoder/Png.hpp"
#include "SDL_filesystem.h"
#include "SDL_error.h"
#include <array>
#include <atomic>
#include <cerrno>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <memory>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <sys/stat.h>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace {

std::atomic<bool> requested{false};

std::filesystem::path directory() {
#ifdef _WIN32
    const wchar_t* configured = _wgetenv(L"ANYPS5_SCREENSHOTS");
#else
    const char* configured = std::getenv("ANYPS5_SCREENSHOTS");
#endif
    if (configured != nullptr && configured[0] != 0) return configured;
    const std::unique_ptr<char, decltype(&SDL_free)> basePath(SDL_GetBasePath(), SDL_free);
    if (!basePath) throw AgcDriver::Screenshot::WriteError(std::string("Screenshot: cannot locate the executable: ") + SDL_GetError());
    return std::filesystem::path(reinterpret_cast<const char8_t*>(basePath.get())) / "anyps5-screenshots";
}

bool triggered() {
    static const std::filesystem::path trigger = [] {
#ifdef _WIN32
        const wchar_t* configured = _wgetenv(L"APS5_SCREENSHOT_TRIGGER");
#else
        const char* configured = std::getenv("APS5_SCREENSHOT_TRIGGER");
#endif
        return configured == nullptr ? std::filesystem::path{} : std::filesystem::path(configured);
    }();
    if (trigger.empty()) return false;
    std::error_code error;
    const auto status = std::filesystem::symlink_status(trigger, error);
    if (status.type() == std::filesystem::file_type::not_found && (!error || error == std::errc::no_such_file_or_directory)) return false;
    if (error) throw std::runtime_error("Screenshot: cannot inspect trigger file: " + error.message());
    if (!std::filesystem::is_regular_file(status)) throw std::runtime_error("Screenshot: trigger must be a regular file");
    const bool consumed = std::filesystem::remove(trigger, error);
    static std::atomic<bool> reported{false};
    if (error) {
        if (!reported.exchange(true)) std::fprintf(stderr, "[gpu] screenshot trigger cannot be consumed yet, trying again at the next frame: %s\n", error.message().c_str());
        return false;
    }
    reported.store(false);
    return consumed;
}

std::string localTimestamp() {
    const std::time_t now = std::time(nullptr);
    std::tm local{};
#ifdef _WIN32
    if (localtime_s(&local, &now) != 0) throw std::runtime_error("Screenshot: cannot read the local time");
#else
    if (localtime_r(&now, &local) == nullptr) throw std::runtime_error("Screenshot: cannot read the local time");
#endif
    char text[32];
    if (std::strftime(text, sizeof(text), "%Y%m%d-%H%M%S", &local) == 0) throw std::runtime_error("Screenshot: cannot format the local time");
    return text;
}

int createExclusive(const std::filesystem::path& path) {
#ifdef _WIN32
    return ::_wopen(path.c_str(), _O_WRONLY | _O_CREAT | _O_EXCL | _O_BINARY | _O_NOINHERIT, _S_IREAD | _S_IWRITE);
#else
    return ::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0666);
#endif
}

bool writeAll(int descriptor, const std::uint8_t* data, std::size_t size) {
    while (size != 0) {
#ifdef _WIN32
        const unsigned int chunk = size > INT_MAX ? INT_MAX : static_cast<unsigned int>(size);
        const int written = ::_write(descriptor, data, chunk);
#else
        const auto written = ::write(descriptor, data, size);
#endif
        if (written < 0 && errno == EINTR) continue;
        if (written <= 0) return false;
        data += written;
        size -= static_cast<std::size_t>(written);
    }
    return true;
}

bool closeFile(int descriptor) {
#ifdef _WIN32
    return ::_close(descriptor) == 0;
#else
    return ::close(descriptor) == 0;
#endif
}

#ifdef _WIN32
bool copyPngToClipboard(std::span<const std::uint8_t> png) {
    const UINT format = RegisterClipboardFormatW(L"PNG");
    if (format == 0) return false;
    HGLOBAL data = GlobalAlloc(GMEM_MOVEABLE, png.size());
    if (data == nullptr) return false;
    if (void* bytes = GlobalLock(data)) {
        std::memcpy(bytes, png.data(), png.size());
        GlobalUnlock(data);
    } else {
        GlobalFree(data);
        return false;
    }

    const HWND owner = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    bool copied = false;
    if (owner != nullptr) {
        if (OpenClipboard(owner)) {
            copied = EmptyClipboard() && SetClipboardData(format, data) != nullptr;
            CloseClipboard();
        }
        DestroyWindow(owner);
    }
    if (!copied) GlobalFree(data);
    return copied;
}
#endif

void copyScreenshotIfRequested(std::span<const std::uint8_t> png) {
#ifdef _WIN32
    const char* clipboard = std::getenv("ANYPS5_SCREENSHOT_CLIPBOARD");
    if (clipboard != nullptr && std::string_view(clipboard) == "1") {
        const bool copied = copyPngToClipboard(png);
        std::fprintf(stderr, "%s\n", copied ? "[gpu] screenshot copied to the clipboard" : "[gpu] screenshot could not be copied to the clipboard");
    }
#else
    static_cast<void>(png);
#endif
}

std::filesystem::path writeUnusedPng(const std::filesystem::path& folder, const std::string& stem, const std::vector<std::uint8_t>& png) {
    for (int index = 0; index < 1000; ++index) {
        const auto path = folder / (index == 0 ? stem + ".png" : stem + "-" + std::to_string(index) + ".png");
        const int descriptor = createExclusive(path);
        if (descriptor < 0) {
            if (errno == EEXIST) continue;
            throw AgcDriver::Screenshot::WriteError("Screenshot: cannot create output file");
        }
        const bool written = writeAll(descriptor, png.data(), png.size());
        const bool closed = closeFile(descriptor);
        if (written && closed) {
            copyScreenshotIfRequested(png);
            return path;
        }
        std::error_code error;
        std::filesystem::remove(path, error);
        throw AgcDriver::Screenshot::WriteError("Screenshot: cannot write output file");
    }
    throw AgcDriver::Screenshot::WriteError("Screenshot: no unused file name for " + stem);
}

}

bool AgcDriver::Screenshot::HdrRequested() {
    const char* value = std::getenv("ANYPS5_SCREENSHOT_HDR");
    return value != nullptr && std::string_view(value) == "1";
}

void AgcDriver::Screenshot::Request() {
    requested.store(true);
}

bool AgcDriver::Screenshot::Take() {
    const bool manual = requested.exchange(false);
    const bool file = triggered();
    return manual || file;
}

std::filesystem::path AgcDriver::Screenshot::Write(std::string_view titleId, std::uint32_t width, std::uint32_t height, std::span<const std::byte> pixels, PixelFormat format) {
    if (titleId.empty()) throw std::invalid_argument("Screenshot: empty title ID");
    const auto pixelCount = pixels.size() / 4;
    if (width == 0 || height == 0 || pixels.size() % 4 != 0 || pixelCount != static_cast<std::uint64_t>(width) * height) {
        throw std::invalid_argument("Screenshot: invalid frame size");
    }
    const bool hdr = format != PixelFormat::Bgra8;
    const std::size_t rgbBytes = hdr ? 6 : 3;
    std::vector<std::uint8_t> rgb;
    if (pixelCount > rgb.max_size() / rgbBytes) throw std::invalid_argument("Screenshot: image is too large");
    rgb.resize(pixelCount * rgbBytes);
    Decoder::Png::EncodeOptions options{.compressionLevel = 1};
    if (hdr) {
        options.bitDepth = 16;
        options.bt2100Pq = true;
        const std::array shifts = format == PixelFormat::Rgb10Pq ? std::array{0u, 10u, 20u} : std::array{20u, 10u, 0u};
        for (std::size_t pixel = 0; pixel < pixelCount; ++pixel) {
            std::uint32_t word = 0;
            std::memcpy(&word, pixels.data() + pixel * 4, sizeof(word));
            for (std::size_t channel = 0; channel < shifts.size(); ++channel) {
                const auto code = (word >> shifts[channel]) & 1023u;
                const auto sample = (code * 65535u + 511u) / 1023u;
                rgb[pixel * 6 + channel * 2] = static_cast<std::uint8_t>(sample >> 8u);
                rgb[pixel * 6 + channel * 2 + 1] = static_cast<std::uint8_t>(sample & 255u);
            }
        }
    } else {
        for (std::size_t pixel = 0; pixel < pixelCount; ++pixel) {
            rgb[pixel * 3] = std::to_integer<std::uint8_t>(pixels[pixel * 4 + 2]);
            rgb[pixel * 3 + 1] = std::to_integer<std::uint8_t>(pixels[pixel * 4 + 1]);
            rgb[pixel * 3 + 2] = std::to_integer<std::uint8_t>(pixels[pixel * 4]);
        }
    }
    const auto png = Decoder::Png::Encode(rgb, width, height, 3, options);
    const auto folder = directory();
    std::error_code error;
    std::filesystem::create_directories(folder, error);
    if (error) throw WriteError("Screenshot: cannot create output directory: " + error.message());
    return writeUnusedPng(folder, std::string(titleId) + "-" + localTimestamp(), png);
}
