#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/LibcxxIosInit.hpp"
#include "prx/libc/include/LibcxxStreamVtables.hpp"
#include "prx/libc/include/LibcxxStreambufTransfer.hpp"
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <string>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif
#include "prx/libc/include/HostStandardStreams.hpp"

namespace {

using GuestLocale::LibcxxIosBase;

#ifdef _WIN32
using ::_close;
using ::_dup;
using ::_dup2;
using ::_fdopen;
using ::_fileno;
#else
int _close(int fd) { return ::close(fd); }
int _dup(int fd) { return ::dup(fd); }
int _dup2(int from, int to) { return ::dup2(from, to); }
std::FILE* _fdopen(int fd, const char* mode) { return ::fdopen(fd, mode); }
int _fileno(std::FILE* file) { return ::fileno(file); }
#endif

std::FILE* DiagnosticStream() {
    static std::FILE* const stream = []() -> std::FILE* {
        const int fd = _dup(_fileno(stderr));
        if (fd < 0) return stderr;
        if (std::FILE* file = _fdopen(fd, "w")) return file;
        _close(fd);
        return stderr;
    }();
    return stream;
}

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::FILE* const out = DiagnosticStream();
    std::fprintf(out, "check failed at line %u\n", location.line());
    std::fflush(out);
    std::abort();
}

class Capture {
public:
    explicit Capture(std::FILE* output) : output(output), file(std::tmpfile()) {
        static_cast<void>(DiagnosticStream());
        Require(file != nullptr && std::fflush(output) == 0);
        const auto fd = _fileno(output);
        saved = _dup(fd);
        Require(saved >= 0 && _dup2(_fileno(file), fd) >= 0);
        Require(std::setvbuf(output, nullptr, _IOFBF, BUFSIZ) == 0);
    }

    ~Capture() {
        Require(std::fflush(output) == 0 && _dup2(saved, _fileno(output)) >= 0);
        Require(_close(saved) == 0 && std::fclose(file) == 0);
    }

    std::string Read() {
        Require(std::fseek(file, 0, SEEK_SET) == 0);
        char bytes[128]{};
        const auto count = std::fread(bytes, 1, sizeof(bytes), file);
        Require(std::ferror(file) == 0 && count < sizeof(bytes));
        return {bytes, count};
    }

private:
    std::FILE* output;
    std::FILE* file;
    int saved;
};

LibcxxIosBase& Ios(void* stream) {
    const auto* const bytes = static_cast<const std::byte*>(stream);
    const void* vptr{};
    std::memcpy(&vptr, bytes, sizeof(vptr));
    const auto& table = _ZTVNSt3__113basic_ostreamIcNS_11char_traitsIcEEEE_nid_postfix;
    Require(vptr == &table.primary.destructors && table.iosOffset == 8);
    auto& ios = *reinterpret_cast<LibcxxIosBase*>(static_cast<std::byte*>(stream) + 8);
    Require(ios.vtable == &table.secondary.destructors);
    return ios;
}

void Write(void* stream, const char* text) {
    Require(_ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEE5writeEPKcl_nid_postfix(stream, text, std::strlen(text)) == stream);
}

void Flush(void* stream) {
    Require(_ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEE5flushEv_nid_postfix(stream) == stream);
}

void CheckStreams() {
    auto* const out = &_ZNSt3__14coutE_nid_postfix;
    auto* const err = &_ZNSt3__14cerrE_nid_postfix;
    auto& outIos = Ios(out);
    auto& errIos = Ios(err);
    constexpr std::uint32_t Unitbuf = 0x2000;
    Require(outIos.flags == 0x1002 && errIos.flags == (0x1002 | Unitbuf));
    Require(outIos.precision == 6 && errIos.precision == 6);
    Require(outIos.width == 0 && errIos.width == 0);
    Require(outIos.state == 0 && errIos.state == 0);
    Require(outIos.exceptions == 0 && errIos.exceptions == 0);
    Require(outIos.buffer != nullptr && errIos.buffer != nullptr && outIos.buffer != errIos.buffer);
    Require(outIos.locale.imp != nullptr && outIos.locale.imp == errIos.locale.imp);
    Require(static_cast<LibcxxStreambuf*>(outIos.buffer)->locale.imp == outIos.locale.imp);
    Require(static_cast<LibcxxStreambuf*>(errIos.buffer)->locale.imp == errIos.locale.imp);

    const void* tie{};
    std::memcpy(&tie, reinterpret_cast<const std::byte*>(err) + 0x90, sizeof(tie));
    Require(tie == out);

    Capture outCapture(stdout);
    Capture errCapture(stderr);
    Write(out, "stdout");
    Flush(out);
    Require(outCapture.Read() == "stdout");
    Write(out, " tied");
    Write(err, "stderr");
    Require(errCapture.Read() == "stderr");
    Require(outCapture.Read() == "stdout tied");
    Require(_ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEE3putEc_nid_postfix(err, '!') == err);
    Flush(err);
    Require(errCapture.Read() == "stderr!");
    Require(outIos.state == 0 && errIos.state == 0);

    auto* const buffer = outIos.buffer;
    outIos.buffer = nullptr;
    _ZNSt3__18ios_base5clearEj_nid_postfix(&outIos, 0);
    Require(outIos.state == 1);
    outIos.buffer = buffer;
    _ZNSt3__18ios_base5clearEj_nid_postfix(&outIos, 0);
    Require(outIos.state == 0 && errIos.state == 0);
}

}

int main() {
    CheckStreams();
    return 0;
}
