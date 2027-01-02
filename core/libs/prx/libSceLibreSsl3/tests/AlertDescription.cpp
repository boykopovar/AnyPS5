#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "LibreSSL3 alert description check failed at line %u\n", location.line());
    std::abort();
}

bool Describes(int value, const char* text) {
    const char* const description = SSL_alert_desc_string_long_nid_disambig1_nid_postfix(value);
    return description != nullptr && std::strcmp(description, text) == 0;
}

void CheckTls13Alert() {
    Require(Describes(109, "missing extension"));
    Require(Describes(0x100 | 109, "missing extension"));
}

void CheckObsoleteAlerts() {
    Require(Describes(21, "unknown"));
    Require(Describes(41, "unknown"));
    Require(Describes(60, "unknown"));
}

void CheckKnownAlerts() {
    Require(Describes(0, "close notify"));
    Require(Describes(10, "unexpected_message"));
    Require(Describes(42, "bad certificate"));
    Require(Describes(90, "user canceled"));
    Require(Describes(110, "unsupported extension"));
    Require(Describes(115, "unknown PSK identity"));
    Require(Describes(-256, "close notify"));
}

void CheckUnknownAlerts() {
    Require(Describes(116, "unknown"));
    Require(Describes(120, "unknown"));
    Require(Describes(-1, "unknown"));
    int known = 0;
    for (int value = 0; value < 256; ++value) {
        if (!Describes(value, "unknown")) ++known;
    }
    Require(known == 28);
}

}

int main() {
    CheckTls13Alert();
    CheckObsoleteAlerts();
    CheckKnownAlerts();
    CheckUnknownAlerts();
    std::puts("LibreSSL3 alert description tests passed");
    return 0;
}
