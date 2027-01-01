#include "prx/libc/include/Api.hpp"
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <string>
#include <utility>

extern "C" FileStream* __stdoutp_nid_postfix;

namespace {

constexpr int FullyBuffered = 0;
constexpr int LineBuffered = 1;

const char* call = "";

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "LINE BUFFERED STREAM: %s: %s (errno %d)\n", call, message, *__error_nid_postfix());
    std::fflush(stderr);
    std::_Exit(1);
}

std::string Contents(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

using Writer = std::function<bool(FileStream*, const std::string&)>;

bool EachByte(const std::string& text, const std::function<int(int)>& put) {
    for (const char byte : text)
        if (put(static_cast<unsigned char>(byte)) != static_cast<unsigned char>(byte)) return false;
    return true;
}

void CheckWriter(const std::string& path, const Writer& write) {
    auto* const stream = fopen_nid_postfix(path.c_str(), "wb");
    Require(stream != nullptr && setvbuf_nid_postfix(stream, nullptr, LineBuffered, 0) == 0, "the stream is not line buffered");
    Require(write(stream, "start"), "a write failed");
    Require(Contents(path).empty(), "text without a newline was written at once");
    Require(write(stream, " one\ntwo"), "a write with a newline inside failed");
    Require(Contents(path).starts_with("start one\n"), "a complete line was not written");
#ifdef _WIN32
    Require(Contents(path) == "start one\n", "the incomplete line was written too");
#endif
    Require(write(stream, " end\n"), "a write that ends the line failed");
    Require(Contents(path) == "start one\ntwo end\n", "the second line was not written");
    Require(write(stream, "rest"), "the last write failed");
    Require(fclose_nid_postfix(stream) == 0 && Contents(path) == "start one\ntwo end\nrest", "fclose lost the rest");
}

void CheckOtherModes(const std::string& path) {
    call = "other modes";
    auto* stream = fopen_nid_postfix(path.c_str(), "wb");
    Require(stream != nullptr && fputs_nid_postfix("a\n", stream) >= 0 && Contents(path).empty(), "a new stream wrote its line at once");
    Require(fflush_nid_postfix(stream) == 0 && setvbuf_nid_postfix(stream, nullptr, LineBuffered, 0) == 0, "line buffering failed");
    Require(fputs_nid_postfix("b\n", stream) >= 0 && Contents(path) == "a\nb\n", "the line was not written");
    Require(setvbuf_nid_postfix(stream, nullptr, FullyBuffered, 4096) == 0, "full buffering failed");
    Require(fputs_nid_postfix("c\n", stream) >= 0 && Contents(path) == "a\nb\n", "a fully buffered stream wrote its line at once");
    Require(fclose_nid_postfix(stream) == 0 && Contents(path) == "a\nb\nc\n", "fclose lost the line");

    stream = fopen_nid_postfix(path.c_str(), "w+b");
    Require(stream != nullptr && setvbuf_nid_postfix(stream, nullptr, LineBuffered, 0) == 0, "line buffering an update stream failed");
    Require(fputs_nid_postfix("first\nsecond", stream) >= 0 && ftell_nid_postfix(stream) == 12, "the position does not count the incomplete line");
    Require(fseek_nid_postfix(stream, 6, 0) == 0 && fgetc_nid_postfix(stream) == 's', "reading back failed");
    Require(fclose_nid_postfix(stream) == 0 && Contents(path) == "first\nsecond", "the update stream lost data");
}

void CheckStandardOutput(const std::string& path) {
    call = "standard output";
    Require(freopen_nid_postfix(path.c_str(), "wb", __stdoutp_nid_postfix) == __stdoutp_nid_postfix, "freopen failed");
    Require(setvbuf_nid_postfix(__stdoutp_nid_postfix, nullptr, LineBuffered, 0) == 0, "line buffering failed");
    Require(puts_nid_postfix("one") >= 0 && Contents(path) == "one\n", "puts did not write its line");
    Require(printf_nid_postfix("%d\n", 2) == 2 && Contents(path) == "one\n2\n", "printf did not write its line");
    Require(fclose_nid_postfix(__stdoutp_nid_postfix) == 0, "fclose failed");
}

}

int main() {
    const std::string path = "anyps5-line-buffered-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const std::array<std::pair<const char*, Writer>, 6> writers{{
        {"fputs", [](FileStream* stream, const std::string& text) { return fputs_nid_postfix(text.c_str(), stream) >= 0; }},
        {"fwrite", [](FileStream* stream, const std::string& text) { return fwrite_nid_postfix(text.data(), 1, text.size(), stream) == text.size(); }},
        {"fprintf", [](FileStream* stream, const std::string& text) { return fprintf_nid_postfix(stream, "%s", text.c_str()) == static_cast<int>(text.size()); }},
        {"fputc", [](FileStream* stream, const std::string& text) { return EachByte(text, [&](int byte) { return fputc_nid_postfix(byte, stream); }); }},
        {"putc_unlocked", [](FileStream* stream, const std::string& text) { return EachByte(text, [&](int byte) { return putc_unlocked_nid_postfix(byte, stream); }); }},
        {"fputws", [](FileStream* stream, const std::string& text) { return fputws_nid_postfix(std::u16string(text.begin(), text.end()).c_str(), stream) >= 0; }},
    }};
    for (const auto& [name, writer] : writers) {
        call = name;
        CheckWriter(path, writer);
    }
    CheckOtherModes(path);
    CheckStandardOutput(path);
    std::filesystem::remove(path);
    return 0;
}
