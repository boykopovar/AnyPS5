#include "prx/libSceHttp/include/Http.hpp"
#include "tests/TemporaryFile.hpp"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <source_location>
#include <string>
#include <string_view>

#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "HTTP memory pool diagnostic check failed at line %u\n", location.line());
    std::abort();
}

void ExpectOutput(std::string_view expected) {
    Require(std::fflush(stdout) == 0);
    auto* captured = TemporaryFile::Open();
    Require(captured != nullptr);
#ifdef _WIN32
    const int output = ::_fileno(stdout);
    const int saved = ::_dup(output);
    Require(saved >= 0 && ::_dup2(::_fileno(captured), output) == 0);
#else
    const int output = ::fileno(stdout);
    const int saved = ::dup(output);
    Require(saved >= 0 && ::dup2(::fileno(captured), output) == output);
#endif
    sceHttpDbgShowMemoryPoolStat();
    Require(std::fflush(stdout) == 0);
#ifdef _WIN32
    Require(::_dup2(saved, output) == 0 && ::_close(saved) == 0);
#else
    Require(::dup2(saved, output) == output && ::close(saved) == 0);
#endif
    std::rewind(captured);
    std::array<char, 128> buffer{};
    std::string actual(buffer.data(), std::fread(buffer.data(), 1, buffer.size(), captured));
    Require(std::feof(captured) && !std::ferror(captured));
    Require(std::fclose(captured) == 0);
    std::erase(actual, '\r');
    if (actual != expected) {
        std::fprintf(stderr, "Expected HTTP memory pool diagnostic:\n%.*sActual diagnostic:\n%s",
                     static_cast<int>(expected.size()), expected.data(), actual.c_str());
        std::abort();
    }
}

constexpr std::string_view EmptyPool = " current      max\n00000000 00000000\n";

} // namespace

int main() {
    ExpectOutput(EmptyPool);

    const int firstContext = sceHttpInit_nid_postfix(0, 0, 0x1000);
    Require(firstContext > 0);
    ExpectOutput(" current      max\n00000000 00001000\n");

    const int secondContext = sceHttpInit_nid_postfix(0, 0, 0x2000);
    Require(secondContext > 0);
    ExpectOutput(" current      max\n00000000 00003000\n");

    const int largeContext = sceHttpInit_nid_postfix(0, 0, std::numeric_limits<std::uint64_t>::max());
    Require(largeContext > 0);
    ExpectOutput(" current      max\n00000000 ffffffffffffffff\n");
    Require(sceHttpTerm_nid_postfix(largeContext) == 0);
    Require(sceHttpTerm_nid_postfix(firstContext) == 0);
    ExpectOutput(" current      max\n00000000 00002000\n");
    Require(sceHttpTerm_nid_postfix(secondContext) == 0);
    ExpectOutput(EmptyPool);
    return 0;
}
