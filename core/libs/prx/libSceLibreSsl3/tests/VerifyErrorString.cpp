#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "LibreSSL3 verify error string check failed at line %u\n", location.line());
    std::abort();
}

constexpr const char* Unknown = "Unknown certificate verification error";

bool Says(std::int64_t error, const char* text) {
    const char* const message = X509_verify_cert_error_string_nid_disambig1_nid_postfix(error);
    return message != nullptr && std::strcmp(message, text) == 0;
}

void CheckAddedCodes() {
    Require(Says(1, "Unspecified certificate verification error"));
    Require(Says(62, "Hostname mismatch"));
    Require(Says(63, "Email address mismatch"));
    Require(Says(64, "IP address mismatch"));
    Require(Says(65, "Invalid certificate verification context"));
    Require(Says(66, "Issuer certificate lookup error"));
    Require(Says(67, "EE certificate key too weak"));
    Require(Says(68, "CA certificate key too weak"));
    Require(Says(69, "CA signature digest algorithm too weak"));
}

void CheckKnownCodes() {
    Require(Says(0, "ok"));
    Require(Says(2, "unable to get issuer certificate"));
    Require(Says(10, "certificate has expired"));
    Require(Says(18, "self signed certificate"));
    Require(Says(20, "unable to get local issuer certificate"));
    Require(Says(40, "proxy certificates not allowed, please set the appropriate flag"));
    Require(Says(54, "CRL path validation error"));
    Require(Says((std::int64_t {1} << 32) | 2, "unable to get issuer certificate"));
}

void CheckUnknownCodes() {
    for (const std::int64_t error : {std::int64_t {55}, std::int64_t {61}, std::int64_t {70}, std::int64_t {80},
             std::int64_t {9999}, std::int64_t {-1}, std::int64_t {1} << 32 | 70})
        Require(Says(error, Unknown));
    Require(X509_verify_cert_error_string_nid_disambig1_nid_postfix(70) == X509_verify_cert_error_string_nid_disambig1_nid_postfix(9999));
    int known = 0;
    for (std::int64_t error = 0; error < 256; ++error) {
        if (!Says(error, Unknown)) ++known;
    }
    Require(known == 63);
}

}

int main() {
    CheckAddedCodes();
    CheckKnownCodes();
    CheckUnknownCodes();
    std::puts("LibreSSL3 verify error string tests passed");
    return 0;
}
