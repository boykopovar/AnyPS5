#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libSceLibreSsl/include/Api.hpp"

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <source_location>
#include <vector>

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "LibreSSL3 ASN1_INTEGER_get check failed at line %u\n", location.line());
    std::abort();
}

constexpr int PositiveInteger = 2;
constexpr int NegativeInteger = 0x102;
constexpr int Enumerated = 10;

constexpr std::uint64_t Asn1Error(std::uint64_t reason) {
    return (13ULL << 24) | (0xfffULL << 12) | reason;
}

constexpr std::uint64_t TooLarge = Asn1Error(223);
constexpr std::uint64_t TooSmall = Asn1Error(224);
constexpr std::uint64_t WrongIntegerType = Asn1Error(225);

std::int64_t Get(int type, std::vector<unsigned char> bytes) {
    Asn1String integer{static_cast<std::int32_t>(bytes.size()), type, bytes.data(), 0};
    return ASN1_INTEGER_get_nid_disambig1_nid_postfix(&integer);
}

void RequireQueue(std::uint64_t error, std::source_location location = std::source_location::current()) {
    Require(ERR_get_error_nid_postfix() == error, location);
    Require(ERR_get_error_nid_postfix() == 0, location);
}

void CheckValues() {
    ERR_clear_error_nid_postfix();
    Require(Get(PositiveInteger, {0x01, 0x00, 0x01}) == 0x10001);
    Require(Get(PositiveInteger, {}) == 0);
    Require(Get(NegativeInteger, {0x01}) == -1);
    Require(Get(PositiveInteger, {0x7f, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff}) == std::numeric_limits<std::int64_t>::max());
    Require(Get(NegativeInteger, {0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}) == std::numeric_limits<std::int64_t>::min());
    Require(ASN1_INTEGER_get_nid_disambig1_nid_postfix(nullptr) == 0);
    RequireQueue(0);
}

void CheckTopBit() {
    ERR_clear_error_nid_postfix();
    Require(Get(PositiveInteger, {0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}) == -1);
    RequireQueue(TooLarge);
    Require(Get(PositiveInteger, {0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff}) == -1);
    RequireQueue(TooLarge);
    Require(Get(NegativeInteger, {0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01}) == -1);
    RequireQueue(TooSmall);
}

void CheckLongSerial() {
    ERR_clear_error_nid_postfix();
    Require(Get(PositiveInteger, {0x03, 0x5a, 0x1c, 0x92, 0x44, 0xe0, 0x7b, 0x11, 0xc8, 0x2d, 0x6f, 0x90, 0x01, 0x3e, 0xa7, 0x55}) == -1);
    RequireQueue(TooLarge);
    Require(Get(NegativeInteger, {0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}) == -1);
    RequireQueue(TooLarge);
}

void CheckWrongType() {
    ERR_clear_error_nid_postfix();
    Require(Get(Enumerated, {0x01}) == -1);
    RequireQueue(WrongIntegerType);
}

void CheckNegativeLength() {
    ERR_clear_error_nid_postfix();
    unsigned char byte = 0x01;
    Asn1String integer{-1, PositiveInteger, &byte, 0};
    Require(ASN1_INTEGER_get_nid_disambig1_nid_postfix(&integer) == -1);
    RequireQueue(0);
}

void CheckErrno() {
    errno = 71;
    Require(Get(PositiveInteger, {0x2a}) == 42);
    Require(errno == 71);
}

}

int main() {
    CheckValues();
    CheckTopBit();
    CheckLongSerial();
    CheckWrongType();
    CheckNegativeLength();
    CheckErrno();
    std::puts("LibreSSL3 ASN1_INTEGER_get tests passed");
    return 0;
}
