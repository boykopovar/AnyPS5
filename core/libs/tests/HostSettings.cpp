#include "prx/libkernel/System/include/HostSettings.hpp"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

using Settings = std::vector<HostSettings::Setting>;

int failures = 0;

void Check(bool value, const std::string& reason) {
    if (value) return;
    ++failures;
    std::fprintf(stderr, "%s\n", reason.c_str());
}

Settings Read(std::string_view text) {
    std::istringstream input{std::string(text)};
    return HostSettings::Parse(input, "anyps5-settings.ini");
}

void Accepts(const char* name, std::string_view text, const Settings& expected) {
    try {
        Check(Read(text) == expected, std::string(name) + ": the settings differ");
    } catch (const std::runtime_error& error) {
        Check(false, std::string(name) + ": " + error.what());
    }
}

void Rejects(const char* name, std::string_view text, int line, std::string_view reason) {
    try {
        Read(text);
    } catch (const std::runtime_error& error) {
        const std::string message = error.what();
        Check(message.find("anyps5-settings.ini:" + std::to_string(line) + ": ") != std::string::npos, std::string(name) + ": wrong line in: " + message);
        Check(message.find(reason) != std::string::npos, std::string(name) + ": wrong reason in: " + message);
        return;
    }
    Check(false, std::string(name) + ": accepted");
}

void SetVariable(const char* name, const char* value) {
#ifdef _WIN32
    _putenv_s(name, value);
#else
    if (*value == '\0') unsetenv(name);
    else setenv(name, value, 1);
#endif
}

void ChecksParse() {
    using namespace std::string_view_literals;
    Accepts("empty", "", {});
    Accepts("comments", "# one\n\n  ; two\r\n\t\n", {});
    Accepts("one", "ANYPS5_FULLSCREEN=1\n", {{"ANYPS5_FULLSCREEN", "1"}});
    Accepts("mark, spaces and comment", "\xEF\xBB\xBF ANYPS5_UPSCALE = fsr # note\r\n", {{"ANYPS5_UPSCALE", "fsr"}});
    Accepts("every name without a final newline",
            "; note\nANYPS5_FULLSCREEN=0\nANYPS5_WINDOW_MODE=borderless\nANYPS5_WINDOW_SIZE=1280x720\nANYPS5_DISPLAY_INDEX=1\n"
            "ANYPS5_ASPECT=keep\nANYPS5_UPSCALE=fsr\nANYPS5_FSR_SHARPNESS=0.5\nAPS5_OUTPUT_RESOLUTION=1920x1080",
            {{"ANYPS5_FULLSCREEN", "0"}, {"ANYPS5_WINDOW_MODE", "borderless"}, {"ANYPS5_WINDOW_SIZE", "1280x720"}, {"ANYPS5_DISPLAY_INDEX", "1"},
             {"ANYPS5_ASPECT", "keep"}, {"ANYPS5_UPSCALE", "fsr"}, {"ANYPS5_FSR_SHARPNESS", "0.5"}, {"APS5_OUTPUT_RESOLUTION", "1920x1080"}});
    Rejects("unknown", "ANYPS5_FULLSCREEN=1\nANYPS5_FULSCREEN=1\n", 2, "unknown setting \"ANYPS5_FULSCREEN\"");
    Rejects("lower case", "anyps5_aspect=keep\n", 1, "unknown setting");
    Rejects("repeated", "ANYPS5_ASPECT=keep\nANYPS5_ASPECT=keep\n", 2, "ANYPS5_ASPECT is set twice");
    Rejects("no separator", "ANYPS5_ASPECT\n", 1, "expected NAME=value");
    Rejects("no name", "=1\n", 1, "expected NAME=value");
    Rejects("no value", "ANYPS5_UPSCALE=\n", 1, "ANYPS5_UPSCALE has no value");
    Rejects("only a comment as value", "ANYPS5_UPSCALE= # fsr\n", 1, "ANYPS5_UPSCALE has no value");
    Rejects("NUL in a value", "ANYPS5_FULLSCREEN=1\nANYPS5_ASPECT=stretch\0junk\n"sv, 2, "the line contains a NUL byte");
    Rejects("NUL in a comment", "# a\0b\n"sv, 1, "the line contains a NUL byte");
    Rejects("UTF-16 little endian", "\xFF\xFE" "A\0N\0"sv, 1, "save the file as UTF-8");
    Rejects("UTF-16 big endian", "\xFE\xFF" "\0A\0N"sv, 1, "save the file as UTF-8");
}

void ChecksApply() {
    SetVariable("ANYPS5_ASPECT", "keep");
    SetVariable("ANYPS5_UPSCALE", "");
    Check(!HostSettings::Apply({"ANYPS5_ASPECT", "stretch"}), "Apply reported a variable that was already set as applied");
    Check(HostSettings::Apply({"ANYPS5_UPSCALE", "fsr"}), "Apply did not report a new variable");
    const char* aspect = std::getenv("ANYPS5_ASPECT");
    const char* upscale = std::getenv("ANYPS5_UPSCALE");
    Check(aspect != nullptr && std::string_view(aspect) == "keep", "Apply replaced a variable that was already set");
    Check(upscale != nullptr && std::string_view(upscale) == "fsr", "Apply did not set a missing variable");
}

void ChecksMissingFile() {
    errno = 42;
    HostSettings::LoadBesideExecutable();
    Check(errno == 42, "a missing settings file changed errno");
}

}

int main() {
    ChecksParse();
    ChecksApply();
    ChecksMissingFile();
    return failures == 0 ? 0 : 1;
}
