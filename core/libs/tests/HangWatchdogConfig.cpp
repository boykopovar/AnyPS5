#include "prx/libc/include/HangWatchdogConfig.hpp"
#include <cstdio>
#include <cstdlib>
#include <initializer_list>

namespace {

void Require(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "hang_watchdog_config_tests: %s\n", message);
        std::exit(1);
    }
}

void DisabledCases() {
    for (const char* value : {static_cast<const char*>(nullptr), "", "0", "00", "000000"}) {
        const auto parsed = Libc::ParseHangDumpSeconds(value);
        Require(parsed.status == Libc::HangDumpParseStatus::Disabled && parsed.seconds == 0,
                "unset, empty, or zero must disable APS5_HANG_DUMP_SECS");
    }
}

void EnabledCases() {
    struct Case {
        const char* input;
        std::uint64_t expected;
    };
    const Case cases[] = {
        {"1", 1},
        {"30", 30},
        {"00045", 45},
        {"86400", 86400},
        {"0086400", 86400},
    };
    for (const auto& entry : cases) {
        const auto parsed = Libc::ParseHangDumpSeconds(entry.input);
        Require(parsed.status == Libc::HangDumpParseStatus::Enabled && parsed.seconds == entry.expected,
                "valid whole seconds in 1..86400 must enable APS5_HANG_DUMP_SECS");
    }
}

void InvalidCases() {
    for (const char* value : {
             "86401",
             "864000",
             "4294968",
             "99999999999999999999999",
             "-1",
             "+10",
             " 10",
             "10 ",
             "10s",
             "1.5",
             "abc",
         }) {
        const auto parsed = Libc::ParseHangDumpSeconds(value);
        Require(parsed.status == Libc::HangDumpParseStatus::Invalid && parsed.seconds == 0,
                "out-of-range, overflow, or malformed values must be rejected");
    }
}

}

int main() {
    DisabledCases();
    EnabledCases();
    InvalidCases();
    return 0;
}
