#include "prx/libSceAgcDriver/Execution/include/HostReport.hpp"
#include "prx/libSceAgcDriver/BootFeatureSwitches.hpp"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <stdexcept>
#include <string>
#include <system_error>
#ifdef _WIN32
#include <windows.h>
#endif

namespace {

int failures = 0;

void Check(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "failed: %s\n", what);
    ++failures;
}

#ifdef __APPLE__
const auto macOSBootEnvironment = AgcDriver::BootFeatureEnvironment();

void TestMacOSBootFeatureStartup() {
    constexpr std::string_view value = "/host-report-test/private-cache";
    const std::string entry = "ANYPS5_SHADER_CACHE_DIR=" + std::string(value);
    Check(std::find(macOSBootEnvironment.begin(), macOSBootEnvironment.end(), entry) != macOSBootEnvironment.end(),
            "the startup environment missed the shader cache path");

    const auto manifest = AgcDriver::FormatBootFeatureManifest(macOSBootEnvironment, AgcDriver::BootFeatureSwitches, {}, {"0", 0, 1, 2});
    const auto redacted = "[features] ANYPS5_SHADER_CACHE_DIR=<set> length=" + std::to_string(value.size()) + '\n';
    Check(manifest.find(redacted) != std::string::npos, "the startup manifest did not report the redacted shader cache path");
    Check(manifest.find(value) == std::string::npos, "the startup manifest exposed the shader cache path");
}
#endif

void SetVariable(const char* name, const char* value) {
#ifdef _WIN32
    Check(_putenv_s(name, value) == 0, "could not set a boot feature test variable");
#else
    Check(setenv(name, value, 1) == 0, "could not set a boot feature test variable");
#endif
}

void ClearVariable(const char* name) {
#ifdef _WIN32
    Check(_putenv_s(name, "") == 0, "could not clear a boot feature test variable");
#else
    Check(unsetenv(name) == 0, "could not clear a boot feature test variable");
#endif
}

bool Scanned(const std::string& prefix) {
    const auto scanned = AgcDriver::BootFeatureEnvironment();
    return std::any_of(scanned.begin(), scanned.end(), [&](const std::string& entry) { return entry.starts_with(prefix); });
}

const char* KnownKind(std::string_view name) {
    const auto& switches = AgcDriver::BootFeatureSwitches;
    const auto found = std::find_if(switches.begin(), switches.end(), [&](const AgcDriver::BootFeatureSwitch& entry) { return name == entry.name; });
    return found == switches.end() ? nullptr : found->kind;
}

std::string Line(const std::vector<std::string>& environment, const std::vector<std::string>& redactions = {}) {
    const auto report = AgcDriver::FormatBootFeatureManifest(environment, AgcDriver::BootFeatureSwitches, redactions, {"0", 0, 1, 2});
    return report.substr(0, report.find('\n') + 1);
}

void TestBootFeatureManifest() {
    const auto& switches = AgcDriver::BootFeatureSwitches;
    const auto byName = [](const AgcDriver::BootFeatureSwitch& left, const AgcDriver::BootFeatureSwitch& right) { return std::string_view(left.name) < std::string_view(right.name); };
    Check(std::is_sorted(switches.begin(), switches.end(), byName), "the boot feature switches are out of order");
    Check(std::adjacent_find(switches.begin(), switches.end(), [](const auto& left, const auto& right) { return std::string_view(left.name) == std::string_view(right.name); }) == switches.end(),
            "a boot feature switch is listed twice");
    Check(KnownKind("ANYPS5_NO_SHADER_CACHE") != nullptr, "the ANYPS5_ switches are not known");
    Check(KnownKind("APS5_FAST_F32") != nullptr && std::string_view(KnownKind("APS5_FAST_F32")) == "presence", "a presence switch does not carry its kind");
    Check(KnownKind("APS5_ADDRESS_COPY_MAX_MIB") != nullptr && std::string_view(KnownKind("APS5_ADDRESS_COPY_MAX_MIB")) == "integer", "an integer switch does not carry its kind");
    Check(KnownKind("APS5_PROBE") != nullptr && std::string_view(KnownKind("APS5_PROBE")) == "string", "a string switch does not carry its kind");
    Check(std::all_of(switches.begin(), switches.end(), [](const auto& entry) { return entry.kind[0] != '\0'; }), "a boot feature switch has no kind");
    Check(AgcDriver::UppercaseEnvironmentName("aps5_fast_f32=value") == "APS5_FAST_F32=value", "a lower-case name was not uppercased");
    Check(AgcDriver::UppercaseEnvironmentName("Anyps5_Gpu=Radeon=x") == "ANYPS5_GPU=Radeon=x", "a mixed-case name was not uppercased or its value changed");
    Check(AgcDriver::UppercaseEnvironmentName("aps5_flag") == "APS5_FLAG", "a name without a value was not uppercased");
    Check(AgcDriver::UppercaseEnvironmentName("aps5_\xc3\xa9=\xc3\xa9") == "APS5_\xc3\xa9=\xc3\xa9", "a byte outside ASCII was changed");
    const AgcDriver::BootFeatureSwitch known[] = {{"ANYPS5_AUDIO_DEVICE", "string"}, {"ANYPS5_LOG_FILE", "string"}, {"ANYPS5_PAD_PLAYER_1_SERIAL", "integer"},
            {"ANYPS5_SHADER_CACHE_DIR", "path"}, {"APS5_BOOL", "boolean"}, {"APS5_CONTROL", "presence"}, {"APS5_EMPTY", "presence"}, {"APS5_FAST_F32", "presence"},
            {"APS5_FLAG", "flag"}, {"APS5_FRAME_CAPTURE", "string"}, {"APS5_LONG", "integer"}, {"APS5_NO_UNLOCKED_DEVICE", "presence"}, {"APS5_NUMBER", "number"},
            {"APS5_PAIR", "integer[,integer]"}, {"APS5_PATHLIKE", "native Unicode path on Windows, UTF-8 path elsewhere"}, {"APS5_PROBE", "string"},
            {"APS5_SPACED", "integer"}, {"APS5_WIDE", "integer"}, {"APS5_WORDS", "integer"}};
    const std::vector<std::string> environment{
            "PATH=/usr/bin",
            "APS5_FAST_F32=1",
            "APS5_FSAT_F32=1",
            "APS5_EMPTY=",
            "APS5_CONTROL=a\"b c\nd",
            "ANYPS5_SHADER_CACHE_DIR=/home/alice/cache",
            "APS5_FRAME_CAPTURE=customer_capture",
            "ANYPS5_LOG_FILE=Alice_session.log",
            "APS5_ALICE_DEBUG=1",
            "APS5_ALICEX_DEBUG=1",
            "APS5_API_TOKEN=secret",
            "APS5_debug=1",
            "APS5_\xc3\x89LISE=\xc3\xa9",
            "APS5_" + std::string(60, 'X') + "=1",
            "ANYPS5_PAD_PLAYER_1_SERIAL=1",
            "ANYPS5_AUDIO_DEVICE=aabbccddeeff",
            "APS5_NO_UNLOCKED_DEVICE=0",
            "APS5_PROBE=a:3",
            "APS5_PAIR=4,5",
            "APS5_BOOL=true",
            "APS5_FLAG=+1",
            "APS5_NUMBER=-1.5e3",
            "APS5_LONG=0x0123456789abcdef012345",
            "APS5_WIDE=0x0123456789abcdef0123456",
            "APS5_WORDS=\xc3\xa9",
            "APS5_PATHLIKE=5",
            "APS5_SPACED= 512\t",
            "APS5_FAST_F32=2",
            "APS5_NO_EQUALS",
            "XAPS5_FAST_F32=1",
    };
    const AgcDriver::BootFeatureBuild build{"0123456789ab", -1, 0x84ae4a8d6906141bull, 0x1a993334164c680eull};
    const auto report = AgcDriver::FormatBootFeatureManifest(environment, known, {"alice", "workstation"}, build);
    const std::string expected =
            "[features] ANYPS5_AUDIO_DEVICE=<set> length=12\n"
            "[features] ANYPS5_LOG_FILE=<set> length=17\n"
            "[features] ANYPS5_PAD_PLAYER_1_SERIAL=\"1\"\n"
            "[features] ANYPS5_SHADER_CACHE_DIR=<set> length=17\n"
            "[features] APS5_ALICEX_DEBUG=<set> unknown\n"
            "[features] <unknown name>=<set> unknown\n"
            "[features] APS5_API_TOKEN=<set> unknown\n"
            "[features] APS5_BOOL=\"true\"\n"
            "[features] APS5_CONTROL=<set> length=7\n"
            "[features] APS5_EMPTY=<set> length=0\n"
            "[features] APS5_FAST_F32=\"1\"\n"
            "[features] APS5_FLAG=\"+1\"\n"
            "[features] APS5_FRAME_CAPTURE=<set> length=16\n"
            "[features] APS5_FSAT_F32=<set> unknown\n"
            "[features] APS5_LONG=<set> length=24\n"
            "[features] APS5_NO_UNLOCKED_DEVICE=\"0\"\n"
            "[features] APS5_NUMBER=\"-1.5e3\"\n"
            "[features] APS5_PAIR=\"4,5\"\n"
            "[features] APS5_PATHLIKE=<set> length=1\n"
            "[features] APS5_PROBE=<set> length=3\n"
            "[features] APS5_SPACED=\"512\"\n"
            "[features] APS5_WIDE=<set> length=25\n"
            "[features] APS5_WORDS=<set> length=2\n"
            "[features] <unknown name>=<set> unknown\n"
            "[features] <unknown name>=<set> unknown\n"
            "[features] <unknown name>=<set> unknown\n";
    Check(report.starts_with(expected), "the set boot features were not listed sorted with only their number and boolean values and safe unknown names");
    const auto summary = report.substr(std::min(expected.size(), report.size()));
    Check(summary.starts_with("[features] known=19 set=26 unknown=7 known_hash=") && summary.ends_with("\n") && std::count(summary.begin(), summary.end(), '\n') == 1,
            "the boot feature summary did not count the known and set switches");
    Check(summary.find(" revision=0123456789ab dirty=unknown shader_cache_build_source_version=84ae4a8d6906141b shader_cache_source_version=1a993334164c680e\n") != std::string::npos,
            "the boot feature summary did not name the revision and both shader cache versions");
    std::string folded = report;
    std::transform(folded.begin(), folded.end(), folded.begin(), [](unsigned char value) { return static_cast<char>(std::tolower(value)); });
    for (const char* leak : {"alice_", "_alice_", "/home", "secret", "customer", "aabbcc", "a:3", "session", "\xc3", "redacted"})
        Check(folded.find(leak) == std::string::npos, "the boot feature manifest printed a value that is not a literal or an unsafe name");
    Check(Line({"APS5_ADDRESS_COPY_MAX_MIB=64"}, {"max"}) == "[features] APS5_ADDRESS_COPY_MAX_MIB=\"64\"\n", "a short user name changed a known switch name");
    Check(Line({"APS5_MAX_UNKNOWN_SWITCH=64"}, {"max"}) == "[features] <unknown name>=<set> unknown\n", "an unknown name with a user name token was printed");
    Check(Line({"APS5_MAXIMUM_UNKNOWN_SWITCH=64"}, {"max"}) == "[features] APS5_MAXIMUM_UNKNOWN_SWITCH=<set> unknown\n", "a user name inside a longer token hid an unknown name");
    Check(Line({"APS5_RED_ACTED=1"}, {"red", "redacted"}) == "[features] <unknown name>=<set> unknown\n", "an unknown name was partly redacted");
    Check(Line({"APS5_PROBE=a:3"}) == "[features] APS5_PROBE=<set> length=3\n", "a string switch value was printed");
    Check(Line({"APS5_NO_UNLOCKED_DEVICE=0"}) == "[features] APS5_NO_UNLOCKED_DEVICE=\"0\"\n", "a presence switch ending in _DEVICE was hidden");
    Check(Line({"ANYPS5_PAD_PLAYER_1_SERIAL=1234"}) == "[features] ANYPS5_PAD_PLAYER_1_SERIAL=<set>\n", "a numeric controller serial was printed");
    Check(Line({"ANYPS5_PAD_PLAYER_4_SERIAL=a1:b2:c3"}) == "[features] ANYPS5_PAD_PLAYER_4_SERIAL=<set>\n", "the length of a controller serial was printed");
    Check(Line({"ANYPS5_PAD_LOG_CONTROLLER_SERIAL=1"}) == "[features] ANYPS5_PAD_LOG_CONTROLLER_SERIAL=\"1\"\n", "a string switch that holds a number hid it");
    Check(Line({"APS5_NO_UNLOCKED_DEVICE=alice"}) == "[features] APS5_NO_UNLOCKED_DEVICE=<set> length=5\n", "a presence switch printed text");
    Check(Line({"APS5_EXACT_DRAW_WRITES=0"}) == "[features] APS5_EXACT_DRAW_WRITES=\"0\"\n", "a string flag hid its 0");
    Check(Line({"APS5_EXACT_DRAW_WRITES=1"}) == "[features] APS5_EXACT_DRAW_WRITES=\"1\"\n", "a string flag hid its 1");
    Check(Line({"APS5_STORAGE_RELEASE_STALLED=8,2"}) == "[features] APS5_STORAGE_RELEASE_STALLED=\"8,2\"\n", "a number list was hidden");
    Check(Line({"ANYPS5_FPS_LIMIT= 512"}) == "[features] ANYPS5_FPS_LIMIT=\"512\"\n", "a number with surrounding spaces was not trimmed");
    Check(Line({"ANYPS5_FPS_LIMIT=\t512 \r\n"}) == "[features] ANYPS5_FPS_LIMIT=\"512\"\n", "a number with surrounding whitespace was not trimmed");
    Check(Line({"APS5_PROBE=0x1063072200"}) == "[features] APS5_PROBE=\"0x1063072200\"\n", "a hex number was hidden");
    Check(Line({"APS5_PROBE=0X0123456789ABCDEF"}) == "[features] APS5_PROBE=\"0X0123456789ABCDEF\"\n", "a 16-digit hex number was hidden");
    Check(Line({"APS5_PROBE=0x0123456789abcdef0"}) == "[features] APS5_PROBE=<set> length=19\n", "a 17-digit hex number was printed");
    Check(Line({"APS5_PROBE=0x"}) == "[features] APS5_PROBE=<set> length=2\n", "a hex prefix without digits was printed");
    Check(Line({"APS5_PROBE=0xfg"}) == "[features] APS5_PROBE=<set> length=4\n", "a hex number with a non-hex digit was printed");
    Check(Line({"APS5_PROBE=compute:32"}) == "[features] APS5_PROBE=<set> length=10\n", "a value with a word was printed");
    Check(Line({"APS5_PROBE=AKIAIOSFODNN7EXAMPLEABCD"}) == "[features] APS5_PROBE=<set> length=24\n", "a key-like value was printed");
    Check(Line({"APS5_PROBE=192.168.1.5"}) == "[features] APS5_PROBE=<set> length=11\n", "an IP address was printed");
    Check(Line({"APS5_PROBE=1.5E+10"}) == "[features] APS5_PROBE=\"1.5E+10\"\n", "a number with an exponent was hidden");
    Check(Line({"APS5_PROBE=-0.000000001e-999"}) == "[features] APS5_PROBE=\"-0.000000001e-999\"\n", "a number at the digit limits was hidden");
    Check(Line({"APS5_PROBE=1e1000"}) == "[features] APS5_PROBE=<set> length=6\n", "a four-digit exponent was printed");
    Check(Line({"APS5_PROBE=0.0000000001"}) == "[features] APS5_PROBE=<set> length=12\n", "ten fraction digits were printed");
    Check(Line({"APS5_PROBE=123456789012"}) == "[features] APS5_PROBE=\"123456789012\"\n", "a twelve-digit number was hidden");
    Check(Line({"APS5_PROBE=1234567890123"}) == "[features] APS5_PROBE=<set> length=13\n", "a thirteen-digit number was printed");
    Check(Line({"APS5_PROBE=1."}) == "[features] APS5_PROBE=<set> length=2\n", "a number with an empty fraction was printed");
    Check(Line({"APS5_PROBE=.5"}) == "[features] APS5_PROBE=<set> length=2\n", "a number without integer digits was printed");
    Check(Line({"APS5_PROBE=1e"}) == "[features] APS5_PROBE=<set> length=2\n", "a number with an empty exponent was printed");
    Check(Line({"APS5_PROBE=+-1"}) == "[features] APS5_PROBE=<set> length=3\n", "a number with two signs was printed");
    Check(Line({"APS5_PROBE=ON"}) == "[features] APS5_PROBE=\"ON\"\n", "an upper-case boolean word was hidden");
    Check(Line({"APS5_PROBE=Yes,no,TRUE,off"}) == "[features] APS5_PROBE=\"Yes,no,TRUE,off\"\n", "a list of boolean words was hidden");
    Check(Line({"APS5_PROBE=y"}) == "[features] APS5_PROBE=<set> length=1\n", "a word that is not a boolean word was printed");
    Check(Line({"APS5_PROBE=1,2,3,4"}) == "[features] APS5_PROBE=\"1,2,3,4\"\n", "a list of four numbers was hidden");
    Check(Line({"APS5_PROBE=1,2,3,4,5"}) == "[features] APS5_PROBE=<set> length=9\n", "a list of five numbers was printed");
    Check(Line({"APS5_PROBE=1,,2"}) == "[features] APS5_PROBE=<set> length=4\n", "a list with an empty item was printed");
    Check(Line({"APS5_PROBE=8, 2"}) == "[features] APS5_PROBE=<set> length=4\n", "a list item with a space was printed");
    Check(Line({"APS5_PROBE=0x0123456789abcdef,0x0123456789ab"}) == "[features] APS5_PROBE=<set> length=33\n", "a list longer than 32 characters was printed");
    Check(Line({"APS5_PROBE=0x0123456789abcdef,0x0123456789a"}) == "[features] APS5_PROBE=\"0x0123456789abcdef,0x0123456789a\"\n", "a list of 32 characters was hidden");
    Check(Line({"APS5_PROBE=  "}) == "[features] APS5_PROBE=<set> length=2\n", "a blank value was printed");
    Check(Line({"APS5_SKIP_SHADER_FILE=1"}) == "[features] APS5_SKIP_SHADER_FILE=<set> length=1\n", "a path switch value was printed");
    Check(Line({"APS5_TRACE_TRIGGER_FILE=1"}) == "[features] APS5_TRACE_TRIGGER_FILE=<set> length=1\n", "a value of a kind that names a path was printed");
    Check(Line({"APS5_BUILDBOX_TRACE=1"}, {"buildbox.corp.example.com"}) == "[features] <unknown name>=<set> unknown\n", "the first label of a full host name was printed");
    Check(Line({"APS5_TRACE_BUILDBOX_CORP_EXAMPLE_COM=1"}, {"buildbox.corp.example.com"}) == "[features] <unknown name>=<set> unknown\n", "a full host name was printed");
    Check(Line({"APS5_DESKTOP_7Q2K9M1_DUMP=1"}, {"DESKTOP-7Q2K9M1"}) == "[features] <unknown name>=<set> unknown\n", "a host name with a hyphen was printed");
    Check(Line({"APS5_7Q2K9M1=1"}, {"desktop-7q2k9m1"}) == "[features] <unknown name>=<set> unknown\n", "a lower-case host name label was printed");
    Check(Line({"APS5_JOHN_DOE_LOG=1"}, {"john_doe"}) == "[features] <unknown name>=<set> unknown\n", "a user name with an underscore was printed");
    Check(Line({"APS5_DOE_LOG=1"}, {"john doe"}) == "[features] <unknown name>=<set> unknown\n", "a label of a user name with a space was printed");
    Check(Line({"APS5_AL_X_DUMP=1"}, {"al.x"}) == "[features] <unknown name>=<set> unknown\n", "a run of short labels was printed");
    Check(Line({"APS5_AL_DUMP_X=1"}, {"al.x"}) == "[features] APS5_AL_DUMP_X=<set> unknown\n", "short labels that are not a run hid an unknown name");
    Check(Line({"APS5_JOHNNY_DOES=1"}, {"john_doe"}) == "[features] APS5_JOHNNY_DOES=<set> unknown\n", "a label inside a longer token hid an unknown name");
    Check(Line({"APS5_X_DUMP=1"}, {"..", "-"}) == "[features] APS5_X_DUMP=<set> unknown\n", "a name of only separators hid an unknown name");
    Check(Line({"APS5_FRAME_CAPTURE=customer_capture"}) == "[features] APS5_FRAME_CAPTURE=<set> length=16\n", "a string switch value was printed");
    Check(Line({"ANYPS5_AUDIO_DEVICE=aabbccddeeff"}) == "[features] ANYPS5_AUDIO_DEVICE=<set> length=12\n", "a bare hardware address in a string switch was printed");
    Check(Line({"APS5_API_TOKEN=secret"}) == "[features] APS5_API_TOKEN=<set> unknown\n", "an unknown switch value was printed");
    Check(Line({"APS5_\xc3\x89LISE=\xc3\xa9"}) == "[features] <unknown name>=<set> unknown\n", "a non-ASCII unknown name was printed");
    Check(Line({"APS5_FAST_F32=\xc3\xa9"}) == "[features] APS5_FAST_F32=<set> length=2\n", "a non-ASCII presence value was printed");
    std::vector<std::string> everything;
    for (const auto& entry : switches) everything.push_back(std::string(entry.name) + "=1");
    for (const auto& redactions : {std::vector<std::string>{"max"}, std::vector<std::string>{"a"}, std::vector<std::string>{"dump", "trace", "aps5", "anyps5"}}) {
        const auto all = AgcDriver::FormatBootFeatureManifest(everything, switches, redactions, {"0", 0, 1, 2});
        std::size_t begin = 0;
        bool verbatim = true;
        for (const auto& entry : switches) {
            const auto end = all.find('\n', begin);
            const std::string_view line = std::string_view(all).substr(begin, end - begin);
            const std::string prefix = std::string("[features] ") + entry.name + "=";
            verbatim = verbatim && line.starts_with(prefix) && line.find("unknown") == std::string_view::npos;
            begin = end + 1;
        }
        Check(verbatim, "a user or host name changed a known switch name");
        Check(all.find(" unknown=0 ") != std::string::npos, "a known switch was counted as unknown");
    }
    const AgcDriver::BootFeatureBuild clean{"0123456789ab", 0, 1, 2};
    const auto none = AgcDriver::FormatBootFeatureManifest({}, known, {}, clean);
    Check(none.starts_with("[features] known=19 set=0 unknown=0 known_hash=") && none.find(" dirty=0 shader_cache_build_source_version=0000000000000001 shader_cache_source_version=0000000000000002\n") != std::string::npos,
            "an environment without switches did not print only the summary");
    const auto hashOf = [](const std::string& text) { return text.substr(text.find("known_hash="), 19); };
    const AgcDriver::BootFeatureSwitch fewer[] = {{"APS5_CONTROL", "presence"}};
    const AgcDriver::BootFeatureSwitch retyped[] = {{"APS5_CONTROL", "string"}};
    Check(hashOf(none) != hashOf(AgcDriver::FormatBootFeatureManifest({}, fewer, {}, clean)), "the known switch hash did not change with the list");
    Check(hashOf(AgcDriver::FormatBootFeatureManifest({}, retyped, {}, clean)) != hashOf(AgcDriver::FormatBootFeatureManifest({}, fewer, {}, clean)), "the known switch hash did not change with a kind");
    const auto unknownBuild = AgcDriver::FormatBootFeatureManifest({}, known, {}, {"", 1, 1, std::nullopt});
    Check(unknownBuild.find(" revision=unknown dirty=1 ") != std::string::npos && unknownBuild.ends_with(" shader_cache_source_version=none\n"),
            "an empty revision or an uncomputed cache version was not named");
    const std::string longRevision(400, 'f');
    Check(AgcDriver::FormatBootFeatureManifest({}, known, {}, {longRevision, 0, 1, 2}).find(" revision=" + longRevision + " dirty=0 ") != std::string::npos, "a long revision was cut");
    Check(Line({"ANYPS5_SHADER_CACHE_DIR=123456"}) == "[features] ANYPS5_SHADER_CACHE_DIR=<set> length=6\n", "a numeric shader cache path was printed");
    Check(Line({"APS5_EBOOT=123456"}) == "[features] APS5_EBOOT=<set> length=6\n", "a numeric executable path was printed");
    for (const std::string name : {"APS5_TRACE_DIR", "APS5_FRAME_CAPTURE", "APS5_DUMP_SUBMITS", "APS5_PAD_SCRIPT", "ANYPS5_INPUT_CONFIG", "ANYPS5_LOG_FILE"}) {
        Check(Line({name + "=12345"}) == "[features] " + name + "=<set> length=5\n", "a numeric value of a path-valued switch was printed");
    }
#ifdef __linux__
    SetVariable("APS5_BOOT_MANIFEST_SCAN", "changed");
    SetVariable("ANYPS5_BOOT_MANIFEST_GONE", "1");
    Check(Scanned("APS5_BOOT_MANIFEST_SCAN=scan=value"), "the initial process environment missed a boot switch");
    Check(!Scanned("ANYPS5_BOOT_MANIFEST_GONE="), "the boot manifest included a runtime addition");
    ClearVariable("APS5_BOOT_MANIFEST_SCAN");
    ClearVariable("ANYPS5_BOOT_MANIFEST_GONE");
    Check(Scanned("APS5_BOOT_MANIFEST_SCAN=scan=value"), "the boot manifest lost a boot switch after a runtime removal");
#else
    SetVariable("APS5_BOOT_MANIFEST_SCAN", "scan=value");
    SetVariable("ANYPS5_BOOT_MANIFEST_GONE", "1");
    const auto scanned = AgcDriver::BootFeatureEnvironment();
    Check(std::count(scanned.begin(), scanned.end(), std::string("APS5_BOOT_MANIFEST_SCAN=scan=value")) == 1, "the environment scan missed a set switch");
    Check(Scanned("ANYPS5_BOOT_MANIFEST_GONE="), "the environment scan missed a second set switch");
    Check(std::none_of(scanned.begin(), scanned.end(), [](const std::string& entry) { return !entry.starts_with("APS5_") && !entry.starts_with("ANYPS5_"); }),
            "the environment scan kept a variable that is not a switch");
    const auto live = AgcDriver::FormatBootFeatureManifest(scanned, switches, {}, clean);
    Check(live.find("[features] APS5_BOOT_MANIFEST_SCAN=<set> unknown\n") != std::string::npos, "a switch the code does not read was not marked unknown");
    ClearVariable("ANYPS5_BOOT_MANIFEST_GONE");
    Check(!Scanned("ANYPS5_BOOT_MANIFEST_GONE="), "the environment scan kept an unset switch");
    ClearVariable("APS5_BOOT_MANIFEST_SCAN");
    Check(!Scanned("APS5_BOOT_MANIFEST_SCAN="), "the boot feature test variable was left set");
#ifdef _WIN32
    Check(::SetEnvironmentVariableW(L"aps5_boot_manifest_wide", L"wide\u00e9") != 0, "could not set a wide boot feature test variable");
    Check(Scanned("APS5_BOOT_MANIFEST_WIDE=wide\xc3\xa9"), "the environment scan missed a variable set with SetEnvironmentVariableW");
    Check(::SetEnvironmentVariableW(L"aps5_boot_manifest_wide", nullptr) != 0, "could not clear a wide boot feature test variable");
    Check(!Scanned("APS5_BOOT_MANIFEST_WIDE="), "the environment scan kept a variable cleared with SetEnvironmentVariableW");
#endif
#endif
}

AgcDriver::HostFacts SampleFacts() {
    AgcDriver::HostFacts facts;
    facts.commit = "0123456789ab";
    facts.os = "Linux 6.1.0-test";
    facts.cpuModel = "Test CPU 9000";
    facts.cpuThreads = 12;
    facts.memoryMiB = 32000;
    facts.cpuMissing = std::vector<std::string>{};
    facts.sdlLinked = "2.30.0";
    facts.sdlCompiled = "2.30.1";
    AgcDriver::HostGpuFacts gpu;
    gpu.name = "Test GPU";
    gpu.type = "discrete";
    gpu.driverName = "test-driver";
    gpu.driverInfo = "Test 1.2.3";
    gpu.vendorId = 0x10de;
    gpu.deviceId = 0x2504;
    gpu.apiVersion = (1u << 22) | (3u << 12) | 280u;
    gpu.driverVersion = 0x12345678;
    gpu.subgroupSize = 32;
    gpu.deviceLocalMiB = 12288;
    gpu.candidates = {"Test GPU", "Other GPU"};
    gpu.presentModes = {"mailbox", "fifo", "immediate"};
    gpu.requirements = {
        {"VK_KHR_swapchain", "extension", true, true},
        {"shaderInt64", "feature", true, true},
        {"VK_EXT_memory_budget", "extension", false, true},
        {"VK_KHR_maintenance5", "extension", false, false},
    };
    gpu.memory = AgcDriver::HostMemoryFacts{256, 4096, true};
    facts.gpu = gpu;
    facts.shaderCache = AgcDriver::HostShaderCacheFacts{true, true, 512};
    facts.environment = {{"ANYPS5_OVERLAY", "1"}, {"APS5_PROFILE_GPU", "1"}};
    return facts;
}

constexpr const char* Golden =
    "AnyPS5 host report (format 1)\n"
    "commit: 0123456789ab\n"
    "[system]\n"
    "os: Linux 6.1.0-test\n"
    "cpu: Test CPU 9000\n"
    "cpu_threads: 12\n"
    "memory_mib: 32000\n"
    "cpu_gate: passed\n"
    "[sdl]\n"
    "linked: 2.30.0\n"
    "compiled: 2.30.1\n"
    "[gpu]\n"
    "device: Test GPU\n"
    "type: discrete\n"
    "vendor_id: 0x10de\n"
    "device_id: 0x2504\n"
    "vulkan_api: 1.3.280\n"
    "driver: test-driver\n"
    "driver_info: Test 1.2.3\n"
    "driver_version: unknown\n"
    "driver_version_raw: 0x12345678\n"
    "subgroup_size: 32\n"
    "device_local_mib: 12288\n"
    "candidates: Test GPU, Other GPU\n"
    "present_modes: fifo, immediate, mailbox\n"
    "present_mode_requested: default\n"
    "[vulkan]\n"
    "VK_KHR_swapchain: extension required present\n"
    "shaderInt64: feature required present\n"
    "VK_EXT_memory_budget: extension optional present\n"
    "VK_KHR_maintenance5: extension optional missing\n"
    "[shader_cache]\n"
    "state: present\n"
    "size_mib: 512\n"
    "[environment]\n"
    "ANYPS5_OVERLAY: 1\n"
    "APS5_PROFILE_GPU: 1\n"
    "[memory]\n"
    "host_visible_device_local_mib: 256\n"
    "host_import_alignment: 4096\n"
    "placed_maps: supported\n";

void GoldenOutput() {
    Check(AgcDriver::FormatHostReport(SampleFacts()) == Golden, "the report differs from the golden text");
}

void OrderIsStable() {
    auto shuffled = SampleFacts();
    std::reverse(shuffled.environment.begin(), shuffled.environment.end());
    std::reverse(shuffled.gpu->requirements.begin(), shuffled.gpu->requirements.end());
    std::reverse(shuffled.gpu->presentModes.begin(), shuffled.gpu->presentModes.end());
    Check(AgcDriver::FormatHostReport(shuffled) == Golden, "the entry order of the input changed the report");
    Check(AgcDriver::FormatHostReport(SampleFacts()) == AgcDriver::FormatHostReport(SampleFacts()), "two formats of the same facts differ");
}

void MissingFactsAreNamed() {
    AgcDriver::HostFacts facts;
    const auto text = AgcDriver::FormatHostReport(facts);
    Check(text.find("os: unavailable\n") != std::string::npos, "an absent OS is not reported as unavailable");
    Check(text.find("cpu_gate: unavailable\n") != std::string::npos, "an unknown CPU gate is not reported as unavailable");
    Check(text.find("device: none selected\n") != std::string::npos, "an absent GPU is not reported");
    Check(text.find("state: unavailable\n") != std::string::npos, "an unknown shader cache is not reported as unavailable");
    Check(text.find("commit: unknown\n") != std::string::npos, "an empty commit is not reported as unknown");
    facts.cpuMissing = std::vector<std::string>{"AVX2", "BMI2"};
    facts.shaderCache = AgcDriver::HostShaderCacheFacts{false, false, 0};
    const auto failed = AgcDriver::FormatHostReport(facts);
    Check(failed.find("cpu_gate: failed, lacks AVX2, BMI2\n") != std::string::npos, "a failed CPU gate does not list the missing extensions");
    Check(failed.find("state: disabled\n") != std::string::npos, "a disabled shader cache is not reported");
    facts.shaderCache = AgcDriver::HostShaderCacheFacts{true, false, 0};
    Check(AgcDriver::FormatHostReport(facts).find("state: absent\n") != std::string::npos, "an absent shader cache directory is not reported");
}

void MemoryFactsAreNamed() {
    auto facts = SampleFacts();
    facts.gpu->memory = AgcDriver::HostMemoryFacts{};
    facts.unavailable = {"cpu: cpuid"};
    const auto text = AgcDriver::FormatHostReport(facts);
    Check(text.find("[memory]\nhost_visible_device_local_mib: 0\n") != std::string::npos, "a GPU without a host visible device local heap does not report zero");
    Check(text.find("[memory]") > text.find("[environment]") && text.find("[memory]") > text.find("[unavailable]"), "the memory section is not last, where readers of the earlier layout stop without rejecting the report");
    Check(text.find("host_import_alignment: unsupported\n") != std::string::npos, "a GPU without host pointer import is not reported as unsupported");
    Check(text.find("placed_maps: unsupported\n") != std::string::npos, "a GPU without placed maps is not reported as unsupported");
    facts.gpu->memory.hostVisibleDeviceLocalMiB = 24576;
    Check(AgcDriver::FormatHostReport(facts).find("host_visible_device_local_mib: 24576\n") != std::string::npos, "a resizable BAR window is not reported in full");
    AgcDriver::HostFacts empty;
    Check(AgcDriver::FormatHostReport(empty).find("[memory]") == std::string::npos, "a report without a GPU lists memory facts");
}

std::string DecodedDriverVersion(AgcDriver::HostDriverVersionScheme scheme, std::uint32_t version) {
    auto facts = SampleFacts();
    facts.gpu->driverVersionScheme = scheme;
    facts.gpu->driverVersion = version;
    const auto text = AgcDriver::FormatHostReport(facts);
    const auto start = text.find("driver_version: ");
    if (start == std::string::npos) return {};
    const auto value = start + std::char_traits<char>::length("driver_version: ");
    return text.substr(value, text.find('\n', value) - value);
}

void DriverVersionsAreDecoded() {
    using Scheme = AgcDriver::HostDriverVersionScheme;
    Check(DecodedDriverVersion(Scheme::Nvidia, 0x9b438000u) == "621.14.0.0", "NVIDIA 621.14 was not decoded");
    Check(DecodedDriverVersion(Scheme::Nvidia, (580u << 22) | (95u << 14) | (5u << 6) | 1u) == "580.95.5.1", "the lower NVIDIA fields were not decoded");
    Check(DecodedDriverVersion(Scheme::IntelWindows, 0x0019485cu) == "101.2140", "Intel 101.2140 on Windows was not decoded");
    Check(DecodedDriverVersion(Scheme::Vulkan, (25u << 22) | (2u << 12) | 8u) == "25.2.8", "a Vulkan-encoded version was not decoded");
    Check(DecodedDriverVersion(Scheme::MoltenVk, 10402u) == "1.4.2", "MoltenVK 1.4.2 was not decoded");
    Check(DecodedDriverVersion(Scheme::MoltenVk, 11210u) == "1.12.10", "a MoltenVK version with two-digit fields was not decoded");
    Check(DecodedDriverVersion(Scheme::Unknown, 0x9b438000u) == "unknown", "a version without a known encoding was decoded");
    const auto text = AgcDriver::FormatHostReport(SampleFacts());
    Check(text.find("driver_version: ") < text.find("driver_version_raw: "), "the decoded version does not precede the raw value");
}

void PathsAndAddressesAreRedacted() {
    Check(AgcDriver::RedactHostText("/home/alice/.cache/shader_cache") == "<path>", "an absolute path was kept");
    Check(AgcDriver::RedactHostText("loaded from ~/games/x") == "loaded from <path>", "a home-relative path was kept");
    Check(AgcDriver::RedactHostText("C:\\Users\\bob\\AppData") == "<path>", "a Windows path was kept");
    Check(AgcDriver::RedactHostText("D:/Users/bob") == "<path>", "a Windows drive path with a slash was kept");
    Check(AgcDriver::RedactHostText("(/usr/lib/libvulkan.so.1)") == "<path>", "a parenthesised path was kept");
    Check(AgcDriver::RedactHostText("https://user:secret@example.org/a") == "<url>", "a URL was kept");
    Check(AgcDriver::RedactHostText("nic 00:1a:2B:3c:4d:5e up") == "nic <redacted> up", "a MAC address was kept");
    Check(AgcDriver::RedactHostText("00-1A-2B-3C-4D-5E") == "<redacted>", "a dashed MAC address was kept");
    Check(AgcDriver::RedactHostText("LAHF/SAHF") == "LAHF/SAHF", "a feature name with a slash was changed");
    Check(AgcDriver::RedactHostText("AMD Radeon RX 6750 XT (RADV NAVI22)") == "AMD Radeon RX 6750 XT (RADV NAVI22)", "a device name was changed");
    Check(AgcDriver::RedactHostText("a\nfake: line\r\tx") == "a fake: line  x", "control characters were kept");
}

void MissingRequirementsAreDescribed() {
    auto facts = SampleFacts();
    Check(AgcDriver::DescribeMissingRequirements(*facts.gpu).empty(), "a GPU with every required item got a message");
    Check(AgcDriver::MissingRequirements(*facts.gpu).empty(), "a GPU with every required item lists missing items");
    facts.gpu->requirements.push_back({"VK_KHR_8bit_storage", "extension", true, false});
    facts.gpu->requirements.push_back({"bufferDeviceAddress", "feature", true, false});
    facts.gpu->requirements.push_back({"VK_KHR_present_wait", "extension", false, false});
    const auto message = AgcDriver::DescribeMissingRequirements(*facts.gpu);
    const std::string expected = "Vulkan: Test GPU (test-driver Test 1.2.3, Vulkan 1.3.280) lacks 2 items AnyPS5 needs: "
        "VK_KHR_8bit_storage (extension), bufferDeviceAddress (feature). Update the graphics driver; an older GPU or driver may not offer them. "
        "Other Vulkan devices on this machine: Other GPU; set ANYPS5_GPU to a part of one name to run on it. "
        "Start again with ANYPS5_HOST_REPORT=1 and attach the report to the issue.";
    Check(message == expected, "the message differs from the expected text");
    Check(message.find("VK_KHR_present_wait") == std::string::npos, "an optional item was listed as needed");
    facts.gpu->candidates = {"Test GPU"};
    facts.gpu->requirements = {{"shaderInt64", "feature", true, false}};
    facts.gpu->driverName.clear();
    facts.gpu->driverInfo.clear();
    const auto single = AgcDriver::DescribeMissingRequirements(*facts.gpu);
    Check(single.find("lacks 1 item AnyPS5 needs: shaderInt64 (feature).") != std::string::npos, "the singular form is wrong");
    Check(single.find("unknown driver") != std::string::npos, "an unknown driver is not named as unknown");
    Check(single.find("Other Vulkan devices") == std::string::npos, "the only device was offered as an alternative");
    facts.gpu->driverName = "HoneyKrisp";
    facts.gpu->requirements = {{"vertexPipelineStoresAndAtomics", "feature", true, false}};
    const auto honeykrisp = AgcDriver::DescribeMissingRequirements(*facts.gpu);
    Check(honeykrisp.find("hk_enable_vertex_pipeline_stores_atomics=true") != std::string::npos, "the Honeykrisp feature opt-in was not named");
    Check(honeykrisp.find("Update the graphics driver") == std::string::npos, "the Honeykrisp feature opt-in was misdiagnosed as an old driver");
    facts.gpu->requirements.push_back({"shaderInt64", "feature", true, false});
    const auto multiple = AgcDriver::DescribeMissingRequirements(*facts.gpu);
    Check(multiple.find("Other missing items may still require a graphics driver update") != std::string::npos, "other missing Honeykrisp features lost their update advice");
    facts.gpu->requirements = {{"shaderInt64", "feature", true, false}};
    const auto unrelated = AgcDriver::DescribeMissingRequirements(*facts.gpu);
    Check(unrelated.find("hk_enable_vertex_pipeline_stores_atomics") == std::string::npos, "the Honeykrisp opt-in was suggested for another missing feature");
    facts.gpu->driverName = "test-driver";
    facts.gpu->requirements = {{"vertexPipelineStoresAndAtomics", "feature", true, false}};
    const auto otherDriver = AgcDriver::DescribeMissingRequirements(*facts.gpu);
    Check(otherDriver.find("hk_enable_vertex_pipeline_stores_atomics") == std::string::npos, "the Honeykrisp opt-in was suggested for another driver");
    facts.gpu->name = "GPU of alice at /home/alice";
    const auto redacted = AgcDriver::DescribeMissingRequirements(*facts.gpu, {"alice"});
    Check(redacted.find("alice") == std::string::npos, "the message leaked a listed name");
}

AgcDriver::HostSources FakeSources() {
    AgcDriver::HostSources sources;
    sources.commit = "feedface";
    sources.os = [] { return std::string("Fake OS 1"); };
    sources.cpuModel = [] { return std::string("Fake CPU"); };
    sources.cpuThreads = [] { return std::uint64_t{8}; };
    sources.memoryMiB = [] { return std::uint64_t{16000}; };
    sources.cpuMissing = [] { return std::vector<std::string>{"BMI2"}; };
    sources.sdlLinked = [] { return std::string("2.30.0"); };
    sources.sdlCompiled = [] { return std::string("2.30.1"); };
    sources.shaderCache = [] { return AgcDriver::HostShaderCacheFacts{true, true, 7}; };
    sources.environment = [] { return std::vector<std::string>{"HOME=/home/alice", "VK_INSTANCE_LAYERS=layer", "APS5_B=2", "ANYPS5_A=1", "SDL_VIDEODRIVER=x11", "NOEQUALS", "=x", "PATH=/bin"}; };
    sources.redactions = [] { return std::vector<std::string>{"alice"}; };
    return sources;
}

void SourcesAreCollected() {
    const auto facts = AgcDriver::CollectHostFacts(FakeSources());
    Check(facts.commit == "feedface" && facts.os == "Fake OS 1" && facts.cpuModel == "Fake CPU", "a text source was not collected");
    Check(facts.cpuThreads == 8 && facts.memoryMiB == 16000, "a number source was not collected");
    Check(facts.cpuMissing && *facts.cpuMissing == std::vector<std::string>{"BMI2"}, "the CPU gate source was not collected");
    Check(facts.sdlLinked == "2.30.0" && facts.sdlCompiled == "2.30.1", "an SDL source was not collected");
    Check(facts.shaderCache && facts.shaderCache->sizeMiB == 7, "the shader cache source was not collected");
    Check(facts.redactions == std::vector<std::string>{"alice"}, "the redaction source was not collected");
    Check(facts.unavailable.empty(), "a working source was reported as unavailable");
    Check(!facts.gpu, "the collector invented a GPU");
    const std::vector<std::pair<std::string, std::string>> environment{{"ANYPS5_A", "1"}, {"APS5_B", "2"}, {"SDL_VIDEODRIVER", "x11"}, {"VK_INSTANCE_LAYERS", "layer"}};
    Check(facts.environment == environment, "the environment was not filtered and sorted");
}

void FailingSourcesAreRecorded() {
    auto sources = FakeSources();
    sources.os = [] () -> std::string { throw std::runtime_error("uname failed"); };
    sources.memoryMiB = nullptr;
    sources.cpuModel = [] () -> std::string { throw std::logic_error("cpuid"); };
    const auto facts = AgcDriver::CollectHostFacts(sources);
    Check(!facts.os && !facts.memoryMiB && !facts.cpuModel, "a failing source produced a value");
    Check(facts.cpuThreads == 8 && facts.sdlLinked == "2.30.0", "a failing source hid the others");
    const std::vector<std::string> unavailable{"os: uname failed", "cpu: cpuid", "memory: no source"};
    Check(facts.unavailable.size() == 3, "the failures were not all recorded");
    for (const auto& item : unavailable) Check(std::find(facts.unavailable.begin(), facts.unavailable.end(), item) != facts.unavailable.end(), item.c_str());
    const auto text = AgcDriver::FormatHostReport(facts);
    Check(text.find("os: unavailable\n") != std::string::npos && text.find("memory_mib: unavailable\n") != std::string::npos, "a failed source is not shown as unavailable");
    Check(text.find("[unavailable]\ncpu: cpuid\nmemory: no source\nos: uname failed\n") != std::string::npos, "the unavailable section is missing or unsorted");
    Check(AgcDriver::FormatHostReport(AgcDriver::CollectHostFacts(FakeSources())).find("[unavailable]") == std::string::npos, "a report with every fact printed an unavailable section");
    auto leaking = facts;
    leaking.unavailable.push_back("environment: cannot read /home/alice/.config");
    Check(AgcDriver::FormatHostReport(leaking).find("alice") == std::string::npos, "a failure message leaked a path");
    AgcDriver::HostSources none;
    const auto empty = AgcDriver::CollectHostFacts(none);
    Check(empty.unavailable.size() == 10 && !empty.os && empty.environment.empty() && empty.redactions.empty(), "an empty source set did not report every source");
}

void RedactionNamesAreDerived() {
    Check(AgcDriver::HostRedactionNames("alice", "alice-pc", "/home/alice/") == std::vector<std::string>{"alice", "alice-pc"}, "the user, host and home names were not derived");
    Check(AgcDriver::HostRedactionNames("alice", "box", "/home/ally") == std::vector<std::string>{"alice", "box", "ally"}, "a home name that differs from the user was dropped");
    Check(AgcDriver::HostRedactionNames("", "", "/home/ally/") == std::vector<std::string>{"ally"}, "a trailing separator hid the home directory name");
    Check(AgcDriver::HostRedactionNames("", "", "C:\\Users\\Bob") == std::vector<std::string>{"Bob"}, "a Windows home directory was not split");
    Check(AgcDriver::HostRedactionNames("", "", "").empty(), "empty inputs produced names");
}

bool Refused(const char* value, std::string& message) {
    try {
        static_cast<void>(AgcDriver::ParseHostReportSetting(value));
    } catch (const std::runtime_error& error) {
        message = error.what();
        return true;
    }
    return false;
}

void SettingIsParsed() {
    Check(!AgcDriver::ParseHostReportSetting(nullptr), "an unset variable turned the report on");
    Check(!AgcDriver::ParseHostReportSetting(""), "an empty value turned the report on");
    Check(!AgcDriver::ParseHostReportSetting("0"), "0 turned the report on");
    Check(AgcDriver::ParseHostReportSetting("1"), "1 did not turn the report on");
    for (const char* bad : {"2", "true", "yes", " 1", "1 ", "01", "-1", "on", "00"}) {
        std::string message;
        Check(Refused(bad, message), bad);
        Check(message.find("ANYPS5_HOST_REPORT") != std::string::npos && message.find(std::string("'") + bad + "'") != std::string::npos, "the refusal does not name the variable and the value");
    }
}

void NamedValuesAreRedacted() {
    const std::vector<std::string> names{"alice", "al", "workstation-7", ""};
    Check(AgcDriver::RedactHostText("user alice on workstation-7", names) == "user <redacted> on <redacted>", "a listed name was kept");
    Check(AgcDriver::RedactHostText("al's radeon", names) == "<redacted>'s radeon", "a short name hit inside a word or was kept");
    Check(AgcDriver::RedactHostText("alicia palice", names) == "alicia palice", "a name inside another word was replaced");
    Check(AgcDriver::RedactHostText("alice-pc", names) == "<redacted>-pc", "a name before a dash was kept");
    Check(AgcDriver::RedactHostText("no names here", {}) == "no names here", "text without names changed");
#ifdef _WIN32
    Check(AgcDriver::RedactHostText("user AlIcE on WORKSTATION-7", names) == "user <redacted> on <redacted>", "a Windows name in another case was kept");
    Check(AgcDriver::RedactHostText("Users/ALICE/cache", names) == "Users/<redacted>/cache", "a Windows name in a forward-slash path was kept");
    Check(AgcDriver::RedactHostText("ALICIA PALICE", names) == "ALICIA PALICE", "a name inside another word was replaced in another case");
    Check(AgcDriver::RedactHostText("user \xc3\xa9lise", {"\xc3\x89LISE"}) == "user <redacted>", "a UTF-8 name in another case was kept");
    Check(AgcDriver::RedactHostText("user \xd0\xb8\xd1\x80\xd0\xb8\xd0\xbd\xd0\xb0", {"\xd0\x98\xd0\xa0\xd0\x98\xd0\x9d\xd0\x90"}) == "user <redacted>", "a UTF-8 Cyrillic name in another case was kept");
    Check(AgcDriver::RedactHostText("user \xd0\xb8\xd1\x80\xd0\xb8\xd0\xbd\xd0\xb0\xd0\xb1", {"\xd0\x98\xd0\xa0\xd0\x98\xd0\x9d\xd0\x90"}) == "user \xd0\xb8\xd1\x80\xd0\xb8\xd0\xbd\xd0\xb0\xd0\xb1", "a name inside a longer word in another script was replaced");
    Check(AgcDriver::RedactHostText("path Users/\xc3\x89lise/cache", {"\xc3\x89LISE"}) == "path Users/<redacted>/cache", "a UTF-8 name in another case in a path was kept");
    Check(AgcDriver::RedactHostText("user \xd0\xb8 \x80", {"\xd0\xb8"}).find("\xd0\xb8") == std::string::npos, "a case-exact name in native ANSI text was kept");
    Check(AgcDriver::RedactHostText("user \xd0\xb8 \x80 \xd0\xb8", {"\xd0\xb8"}).find("\xd0\xb8") == std::string::npos, "a case-exact name in native ANSI contextual text was kept");
    Check(AgcDriver::RedactHostText("a\x80\x84" "b", {}).find("\x80\x84") != std::string::npos, "a byte the code page cannot represent was changed");
    Check(AgcDriver::RedactHostText("user \x80 alice", {"alice"}).find("alice") == std::string::npos, "a name in a text the code page cannot represent was kept");
    Check(AgcDriver::RedactHostText("user \x80 ALICE", {"alice"}).find("ALICE") == std::string::npos, "a name in another case in a text the code page cannot represent was kept");
#else
    Check(AgcDriver::RedactHostText("user AlIcE on WORKSTATION-7", names) == "user AlIcE on WORKSTATION-7", "a POSIX name in another case was replaced");
#endif
    auto facts = SampleFacts();
    facts.redactions = {"alice", "workstation-7"};
    facts.os = "Linux workstation-7 6.1";
    facts.gpu->name = "GPU of alice";
    facts.environment.push_back({"APS5_NOTE", "alice"});
    const auto text = AgcDriver::FormatHostReport(facts);
    Check(text.find("alice") == std::string::npos && text.find("workstation-7") == std::string::npos, "a listed name reached the report");
    Check(text.find("os: Linux <redacted> 6.1\n") != std::string::npos, "the host name was not replaced in the OS line");
    Check(text.find("device: GPU of <redacted>\n") != std::string::npos, "the user name was not replaced in the GPU name");
#ifdef _WIN32
    auto mixed = SampleFacts();
    mixed.redactions = {"alice", "workstation-7"};
    mixed.environment.push_back({"APS5_NOTE", "user ALICE on Workstation-7 at Users/ALICE/cache"});
    const auto mixedText = AgcDriver::FormatHostReport(mixed);
    Check(mixedText.find("ALICE") == std::string::npos && mixedText.find("Workstation-7") == std::string::npos, "a mixed-case name reached the Windows report");
    Check(mixedText.find("APS5_NOTE: user <redacted> on <redacted> at Users/<redacted>/cache\n") != std::string::npos, "a mixed-case name was not replaced in the Windows report");
    auto unicode = SampleFacts();
    unicode.redactions = {"\xc3\x89LISE"};
    unicode.environment.push_back({"APS5_NOTE", "user \xc3\xa9lise"});
    const auto unicodeText = AgcDriver::FormatHostReport(unicode);
    Check(unicodeText.find("\xc3\xa9lise") == std::string::npos, "a UTF-8 name reached the Windows report");
    Check(unicodeText.find("APS5_NOTE: user <redacted>\n") != std::string::npos, "a UTF-8 name was not replaced in the Windows report");
    auto ansi = SampleFacts();
    ansi.redactions = {"\xd0\xb8"};
    ansi.environment.push_back({"APS5_NOTE", "user \xd0\xb8 \x80 \xd0\xb8"});
    const auto ansiText = AgcDriver::FormatHostReport(ansi);
    Check(ansiText.find("\xd0\xb8") == std::string::npos, "a case-exact name reached the Windows report in native ANSI text");
#endif
}

void FormattedReportHasNoSensitiveText() {
    auto facts = SampleFacts();
    facts.os = "Linux 6.1 /home/alice/kernel";
    facts.cpuModel = "CPU at \\\\server\\share";
    facts.gpu->driverInfo = "Mesa 24 /usr/lib/x86_64-linux-gnu/dri/radeonsi_dri.so";
    facts.gpu->candidates.push_back("Dev 00:11:22:33:44:55");
    facts.environment.push_back({"ANYPS5_SHADER_CACHE_DIR", "/home/alice/cache"});
    facts.environment.push_back({"APS5_TRACE_DIR", "C:\\Users\\alice\\trace"});
    facts.environment.push_back({"APS5_NOTE", "line\nINJECTED: yes"});
    const auto text = AgcDriver::FormatHostReport(facts);
    for (const char* forbidden : {"alice", "/home", "/usr", "C:\\", "00:11:22", "\\\\server", "\nINJECTED"})
        Check(text.find(forbidden) == std::string::npos, forbidden);
    Check(text.find("ANYPS5_SHADER_CACHE_DIR: <path>\n") != std::string::npos, "an environment path value was not replaced");
    Check(text.find("driver_info: Mesa 24 <path>\n") != std::string::npos, "a path in the driver info was not replaced");
    Check(text.find("APS5_NOTE: line INJECTED: yes\n") != std::string::npos, "a newline in a value was not flattened");
}

void WriteBytes(const std::filesystem::path& path, std::size_t bytes) {
    std::ofstream file(path, std::ios::binary);
    const std::string block(bytes, 'x');
    file.write(block.data(), static_cast<std::streamsize>(block.size()));
    Check(file.good(), "a shader cache fixture file was not written");
}

void ShaderCacheIsMeasured() {
    Check(!AgcDriver::MeasureShaderCache({}).enabled, "an unset shader cache directory was reported as enabled");
    const auto root = std::filesystem::temp_directory_path() / ("aps5-host-report-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    const auto missing = AgcDriver::MeasureShaderCache(root);
    Check(missing.enabled && !missing.present, "a missing shader cache directory was reported as present");
    std::filesystem::create_directories(root / "version");
    WriteBytes(root / "first.bin", 1u << 20u);
    WriteBytes(root / "version" / "second.bin", 2u << 20u);
    const auto measured = AgcDriver::MeasureShaderCache(root);
    Check(measured.enabled && measured.present, "an existing shader cache directory was not reported as present");
    Check(measured.sizeMiB == 3, "the shader cache size does not count every file");
#ifdef _WIN32
    const auto pendingPath = std::filesystem::absolute(root) / "version" / "pending.bin";
    WriteBytes(pendingPath, 4u << 20u);
    const HANDLE pending = ::CreateFileW(pendingPath.c_str(), DELETE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    Check(pending != INVALID_HANDLE_VALUE, "the delete-pending shader cache fixture file was not opened");
    if (pending != INVALID_HANDLE_VALUE) {
        FILE_DISPOSITION_INFO disposition{TRUE};
        Check(::SetFileInformationByHandle(pending, FileDispositionInfo, &disposition, sizeof(disposition)) != 0, "the shader cache fixture file was not marked for deletion");
        const HANDLE probe = ::CreateFileW(pendingPath.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        Check(probe == INVALID_HANDLE_VALUE, "a delete-pending fixture file could still be opened, so it cannot show that no file is opened");
        if (probe != INVALID_HANDLE_VALUE) ::CloseHandle(probe);
        const auto withPending = AgcDriver::MeasureShaderCache(root);
        Check(withPending.sizeMiB == 7, "the shader cache size opened each file instead of reading the directory listing: a listed file that cannot be opened was not counted");
        ::CloseHandle(pending);
    }
#endif
    std::error_code error;
    std::filesystem::remove_all(root, error);
}

}

int main() {
#ifdef __APPLE__
    TestMacOSBootFeatureStartup();
#endif
    TestBootFeatureManifest();
    GoldenOutput();
    OrderIsStable();
    MissingFactsAreNamed();
    MemoryFactsAreNamed();
    DriverVersionsAreDecoded();
    PathsAndAddressesAreRedacted();
    NamedValuesAreRedacted();
    SettingIsParsed();
    MissingRequirementsAreDescribed();
    SourcesAreCollected();
    FailingSourcesAreRecorded();
    RedactionNamesAreDerived();
    FormattedReportHasNoSensitiveText();
    ShaderCacheIsMeasured();
    return failures == 0 ? 0 : 1;
}
