#include "prx/libSceLibreSsl/libSceLibreSsl.hpp"
#include "prx/libSceLibreSsl/include/Error.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <string>

namespace {

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "failed: %s\n", message);
    std::abort();
}

template <typename TAction>
void RequireThrows(TAction action, const char* message) {
    try {
        action();
    } catch (const std::exception&) {
        return;
    }
    Require(false, message);
}

constexpr std::uint64_t ErrorCode(int library, int reason) {
    return (static_cast<std::uint64_t>(library) << 24) | (static_cast<std::uint64_t>(0xfff) << 12) |
           static_cast<std::uint64_t>(reason);
}

void NullFile() {
    Require(X509_load_crl_file_nid_postfix(nullptr, nullptr, 1) == 1,
        "a null file returns one without a context");
    auto* lookup = reinterpret_cast<LibreSslX509Lookup*>(1);
    Require(X509_load_crl_file_nid_postfix(lookup, nullptr, 3) == 1,
        "a null file returns one before the type");
}

void MissingFile(const std::string& path) {
    ERR_clear_error_nid_postfix();
    Require(X509_load_crl_file_nid_postfix(nullptr, path.c_str(), 1) == 0,
        "a missing file returns zero");
    Require((ERR_get_error_nid_postfix() >> 24) == 2, "a missing file queues the system error");
    Require(ERR_get_error_nid_postfix() == ErrorCode(32, 2), "a missing file queues the BIO error");
    Require(ERR_get_error_nid_postfix() == ErrorCode(11, 2), "a missing file queues the X509 error");
    Require(ERR_get_error_nid_postfix() == 0, "a missing file queues no other error");
}

void InvalidType(const std::string& path) {
    ERR_clear_error_nid_postfix();
    Require(X509_load_crl_file_nid_postfix(nullptr, path.c_str(), 3) == 0,
        "an invalid type returns zero");
    Require(ERR_get_error_nid_postfix() == ErrorCode(11, 100) && ERR_get_error_nid_postfix() == 0,
        "an invalid type queues the X509 file type error");
}

void EmptyPem(const std::string& path) {
    ERR_clear_error_nid_postfix();
    Require(X509_load_crl_file_nid_postfix(nullptr, path.c_str(), 1) == 0,
        "an empty PEM file returns zero");
    Require(ERR_get_error_nid_postfix() == ErrorCode(9, 108),
        "an empty PEM file queues the PEM no-start-line error");
    Require(ERR_get_error_nid_postfix() == ErrorCode(11, 9),
        "an empty PEM file queues the X509 PEM error");
    Require(ERR_get_error_nid_postfix() == 0, "an empty PEM file queues no other error");
}

void Unsupported(const std::string& path) {
    RequireThrows([&] { X509_load_crl_file_nid_postfix(nullptr, path.c_str(), 1); },
        "a PEM CRL record throws");
    RequireThrows([&] { X509_load_crl_file_nid_postfix(nullptr, path.c_str(), 2); },
        "an ASN1 CRL file throws");
}

}

int main() {
    std::array<void*, 10> api{};
    ApplicationHeapRegister_nid_no_patch(api.data());

    const std::string base = "anyps5-crl-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const std::string missing = base + "-missing.pem";
    const std::string empty = base + "-empty.pem";
    const std::string crl = base + "-crl.pem";
    FileStream* emptyFile = fopen_nid_postfix(empty.c_str(), "w");
    Require(emptyFile != nullptr, "create empty PEM file");
    Require(fclose_nid_postfix(emptyFile) == 0, "close empty PEM file");
    FileStream* crlFile = fopen_nid_postfix(crl.c_str(), "w");
    Require(crlFile != nullptr, "create PEM CRL file");
    constexpr char CrlPem[] = "-----BEGIN X509 CRL-----\nAAAA\n-----END X509 CRL-----\n";
    Require(fwrite_nid_postfix(CrlPem, 1, sizeof(CrlPem) - 1, crlFile) == sizeof(CrlPem) - 1,
        "write PEM CRL file");
    Require(fclose_nid_postfix(crlFile) == 0, "close PEM CRL file");

    NullFile();
    MissingFile(missing);
    InvalidType(crl);
    EmptyPem(empty);
    Unsupported(crl);

    remove_nid_postfix(empty.c_str());
    remove_nid_postfix(crl.c_str());
    std::puts("libSceLibreSsl X509_load_crl_file tests passed");
    return 0;
}
