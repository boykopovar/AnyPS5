#include "PassStream.hpp"
#include <array>
#include <charconv>
#include <stdexcept>
#include <string_view>
#include <utility>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#else
#include <unistd.h>
#endif

namespace AgcDriver {

namespace {

constexpr std::string_view HandlePrefix = "handle:";
constexpr std::uint64_t RecordMark = 0x5041535342595445ull;
constexpr std::uint64_t LongestName = 256;
constexpr std::uint64_t LongestRun = 1ull << 32u;
constexpr std::size_t BufferBytes = 1u << 20u;

std::FILE* openHandle(std::string_view text, bool writing) {
    std::uint64_t handle = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), handle);
    if (error != std::errc{} || end != text.data() + text.size()) throw std::runtime_error("pass stream: the handle is not a number");
#ifdef _WIN32
    const int descriptor = _open_osfhandle(static_cast<std::intptr_t>(handle), writing ? _O_BINARY : _O_RDONLY | _O_BINARY);
    return descriptor < 0 ? nullptr : _fdopen(descriptor, writing ? "wb" : "rb");
#else
    return ::fdopen(static_cast<int>(handle), writing ? "wb" : "rb");
#endif
}

std::FILE* open(const std::filesystem::path& target, bool writing) {
    const auto text = target.string();
    std::FILE* file = nullptr;
    if (text.starts_with(HandlePrefix)) file = openHandle(std::string_view(text).substr(HandlePrefix.size()), writing);
#ifdef _WIN32
    else file = _wfopen(target.c_str(), writing ? L"wb" : L"rb");
#else
    else file = std::fopen(target.c_str(), writing ? "wb" : "rb");
#endif
    if (file == nullptr) throw std::runtime_error("pass stream: cannot open " + text);
    std::setvbuf(file, nullptr, _IOFBF, BufferBytes);
    return file;
}

}

PassStream::PassStream(std::FILE* opened) : file(opened) {}

PassStream PassStream::Writer(const std::filesystem::path& target) { return PassStream(open(target, true)); }

PassStream PassStream::Reader(const std::filesystem::path& source) { return PassStream(open(source, false)); }

void PassStream::write(const void* data, std::size_t bytes) {
    if (bytes != 0 && std::fwrite(data, 1, bytes, file.get()) != bytes) throw std::runtime_error("pass stream: cannot write, the reading side may have ended");
}

bool PassStream::read(void* data, std::size_t bytes) {
    return bytes == 0 || std::fread(data, 1, bytes, file.get()) == bytes;
}

void PassStream::Send(const std::string& pass, std::span<const StreamedRun> runs) {
    const std::array<std::uint64_t, 3> header{RecordMark, pass.size(), runs.size()};
    write(header.data(), sizeof(header));
    write(pass.data(), pass.size());
    for (const auto& run : runs) {
        const std::array<std::uint64_t, 2> place{run.address, run.bytes.size()};
        write(place.data(), sizeof(place));
        write(run.bytes.data(), run.bytes.size());
    }
    if (std::fflush(file.get()) != 0) throw std::runtime_error("pass stream: cannot write, the reading side may have ended");
}

std::vector<StreamedRun> PassStream::Take(const std::string& pass) {
    if (const auto found = early.find(pass); found != early.end()) {
        auto runs = std::move(found->second);
        early.erase(found);
        return runs;
    }
    for (;;) {
        std::array<std::uint64_t, 3> header{};
        if (!read(header.data(), sizeof(header))) throw std::runtime_error("pass stream: the reference ended without pass " + pass);
        if (header[0] != RecordMark || header[1] > LongestName) throw std::runtime_error("pass stream: the reference is not a pass stream");
        std::string name(static_cast<std::size_t>(header[1]), '\0');
        bool whole = read(name.data(), name.size());
        std::vector<StreamedRun> runs;
        for (std::uint64_t index = 0; whole && index < header[2]; ++index) {
            std::array<std::uint64_t, 2> place{};
            whole = read(place.data(), sizeof(place));
            if (!whole) break;
            if (place[1] > LongestRun) throw std::runtime_error("pass stream: the reference is not a pass stream");
            auto& run = runs.emplace_back(StreamedRun{place[0], std::vector<std::byte>(static_cast<std::size_t>(place[1]))});
            whole = read(run.bytes.data(), run.bytes.size());
        }
        if (!whole) throw std::runtime_error("pass stream: the reference ended inside pass " + name);
        if (name == pass) return runs;
        early.insert_or_assign(std::move(name), std::move(runs));
    }
}

}
