#include "PassStream.hpp"
#include <algorithm>
#include <array>
#include <charconv>
#include <stdexcept>
#include <string_view>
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
constexpr std::uint64_t EndMark = 0x5041535353454e44ull;
constexpr std::uint64_t LongestName = 256;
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

template <class Value>
bool PassStream::read(std::vector<Value>& values, std::uint64_t count) {
    constexpr std::uint64_t Piece = BufferBytes / sizeof(Value);
    while (values.size() < count) {
        const auto known = values.size();
        const auto wanted = static_cast<std::size_t>(std::min<std::uint64_t>(Piece, count - known));
        values.resize(known + wanted);
        if (std::fread(values.data() + known, sizeof(Value), wanted, file.get()) != wanted) return false;
    }
    return true;
}

void PassStream::Send(const std::string& name, const StreamedPass& pass) {
    const std::array<std::uint64_t, 4> header{RecordMark, name.size(), pass.runs.size(), pass.bytes.size()};
    write(header.data(), sizeof(header));
    write(name.data(), name.size());
    write(pass.runs.data(), pass.runs.size() * sizeof(StreamedPass::Run));
    write(pass.bytes.data(), pass.bytes.size());
    if (std::fflush(file.get()) != 0) throw std::runtime_error("pass stream: cannot write, the reading side may have ended");
}

void PassStream::Finish() {
    const std::array<std::uint64_t, 4> header{EndMark};
    write(header.data(), sizeof(header));
    if (std::fflush(file.get()) != 0) throw std::runtime_error("pass stream: cannot write, the reading side may have ended");
}

std::optional<std::pair<std::string, StreamedPass>> PassStream::next() {
    if (finished) return std::nullopt;
    std::array<std::uint64_t, 4> header{};
    const auto started = std::fread(header.data(), 1, sizeof(header), file.get());
    if (started == 0 && std::feof(file.get()) != 0) return std::nullopt;
    if (started != sizeof(header)) throw std::runtime_error("pass stream: the reference ended inside the header of a pass");
    if (header == std::array<std::uint64_t, 4>{EndMark}) {
        finished = true;
        return std::nullopt;
    }
    if (header[0] != RecordMark || header[1] > LongestName) throw std::runtime_error("pass stream: the reference is not a pass stream");
    std::vector<char> letters;
    if (!read(letters, header[1])) throw std::runtime_error("pass stream: the reference ended inside the name of a pass");
    std::string name(letters.begin(), letters.end());
    StreamedPass pass;
    if (!read(pass.runs, header[2]) || !read(pass.bytes, header[3])) throw std::runtime_error("pass stream: the reference ended inside pass " + name);
    auto left = header[3];
    for (const auto& run : pass.runs) {
        if (run.bytes == 0 || run.bytes > left) throw std::runtime_error("pass stream: the runs of pass " + name + " do not fit its bytes");
        left -= run.bytes;
    }
    if (left != 0) throw std::runtime_error("pass stream: the runs of pass " + name + " do not fit its bytes");
    return std::pair{std::move(name), std::move(pass)};
}

StreamedPass PassStream::Take(const std::string& name) {
    if (const auto found = early.find(name); found != early.end()) {
        auto pass = std::move(found->second);
        early.erase(found);
        return pass;
    }
    while (auto record = next()) {
        if (record->first == name) return std::move(record->second);
        if (!early.emplace(record->first, std::move(record->second)).second) throw std::runtime_error("pass stream: the reference holds pass " + record->first + " twice");
    }
    throw std::runtime_error("pass stream: the reference ended without pass " + name);
}

void PassStream::End() {
    if (early.empty()) {
        auto record = next();
        if (!record && !finished) throw std::runtime_error("pass stream: the reference ends without its end mark, the replay that wrote it did not finish");
        if (!record) return;
        early.insert(std::move(*record));
    }
    throw std::runtime_error("pass stream: the reference holds pass " + early.begin()->first + ", which this replay did not run");
}

}
